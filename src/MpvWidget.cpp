#include "MpvWidget.h"
#include "MpvHelpers.h"
#include "PlaylistSession.h"
#include "YtDlpOptions.h"

#include <QByteArray>
#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QGuiApplication>
#include <QMetaObject>
#include <QOpenGLContext>
#include <QOpenGLFunctions>
#include <QOpenGLWidget>
#include <QPainter>
#include <QPalette>
#include <QRegularExpression>
#include <QSettings>
#include <QSurfaceFormat>
#include <QTemporaryDir>
#include <QThread>
#include <QWindow>

#include <mpv/client.h>
#include <mpv/render_gl.h>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <stdexcept>
#include <utility>
#include <vector>

namespace {

void *getProcAddress(void *, const char *name)
{
    QOpenGLContext *ctx = QOpenGLContext::currentContext();
    if (!ctx)
        return nullptr;
    return reinterpret_cast<void *>(ctx->getProcAddress(QByteArray(name)));
}

QVariant nodeToVariant(const mpv_node *node)
{
    switch (node->format) {
    case MPV_FORMAT_STRING:
        return QString::fromUtf8(node->u.string);
    case MPV_FORMAT_FLAG:
        return node->u.flag != 0;
    case MPV_FORMAT_INT64:
        return static_cast<qlonglong>(node->u.int64);
    case MPV_FORMAT_DOUBLE:
        return node->u.double_;
    case MPV_FORMAT_NODE_ARRAY: {
        QVariantList list;
        for (int i = 0; i < node->u.list->num; ++i)
            list.append(nodeToVariant(&node->u.list->values[i]));
        return list;
    }
    case MPV_FORMAT_NODE_MAP: {
        QVariantMap map;
        for (int i = 0; i < node->u.list->num; ++i)
            map.insert(QString::fromUtf8(node->u.list->keys[i]), nodeToVariant(&node->u.list->values[i]));
        return map;
    }
    default:
        return {};
    }
}

// Player state mirrored by widgets through propertyUpdated() only.
constexpr const char *kStateProperties[] = {
    "time-pos", "duration", "playlist", "chapter-list", "path", "idle-active", "playlist-pos", "metadata",
    "loop-file", "loop-playlist", "video-unscaled", "video-aspect-override", "eof-reached",
};

// Properties whose changes are also forwarded through propertyChanged().
constexpr const char *kObservedProperties[] = {
    "volume", "mute", "speed", "pause", "audio-delay", "sub-delay", "sub-scale", "sub-pos",
};

// Whether `entry` can go into a temporary M3U playlist and come back out
// unchanged. Streams are loaded one by one: mpv trusts entries of a playlist
// file less than ones it is given directly.
bool isBatchable(const QString &entry)
{
    if (entry.isEmpty() || entry.contains(QLatin1Char('\n')) || entry.contains(QLatin1Char('\r'))
        || entry.trimmed() != entry || entry.startsWith(QLatin1Char('#')))
        return false;
    return !entry.contains(QLatin1String("://")) || entry.startsWith(QLatin1String("file://"));
}

// How often widgets mirroring the playback position are updated: smooth
// enough for the seekbar, and a fraction of the per-frame reports.
constexpr int kTimePosIntervalMs = 100;

// Well below the ~1000 unanswered requests mpv accepts per client.
constexpr int kMaxPendingReplies = 256;

// The software output draws at most this many pixels per frame (1080p) and
// scales the picture up from there: the CPU does all the work.
constexpr qint64 kMaxSoftwarePixels = 1920LL * 1080LL;
// A frame that takes this long to reach the screen while the window is in
// front counts as slow; after kStallFrames of them renderStalled() goes out.
constexpr int kStallMs = 1500;
constexpr int kStallFrames = 3;

std::optional<MpvWidget::VideoOutput> s_videoOutputOverride;

QString settingsFile()
{
    return PlaylistSession::configDir() + QStringLiteral("/settings.ini");
}

const QStringList kSubtitleExtensions{
    QStringLiteral("srt"), QStringLiteral("ass"), QStringLiteral("ssa"), QStringLiteral("vtt"),
    QStringLiteral("sub"), QStringLiteral("idx"), QStringLiteral("sup"), QStringLiteral("smi"),
};

} // namespace

// Draws the video with OpenGL, filling the MpvWidget it belongs to. Mouse
// events go straight to the MpvWidget (and on to the window).
class MpvGlSurface : public QOpenGLWidget
{
public:
    explicit MpvGlSurface(MpvWidget *owner)
        : QOpenGLWidget(owner)
        , m_owner(owner)
    {
        setObjectName(QStringLiteral("MpvGlSurface"));
        setAttribute(Qt::WA_TransparentForMouseEvents);
        setFocusPolicy(Qt::NoFocus);
    }

protected:
    void initializeGL() override { m_owner->initializeGl(); }
    void paintGL() override { m_owner->paintGl(); }

private:
    MpvWidget *m_owner;
};

void MpvWidget::prepareGraphics()
{
#ifdef Q_OS_MACOS
    // macOS hands out OpenGL 2.1 unless a core profile is asked for, and all
    // the contexts of a window have to agree on it, so it is the default
    // format. mpv needs 3.x for its scalers and to be given VideoToolbox's
    // frames without copying them.
    QSurfaceFormat format = QSurfaceFormat::defaultFormat();
    format.setVersion(4, 1);
    format.setProfile(QSurfaceFormat::CoreProfile);
    QSurfaceFormat::setDefaultFormat(format);
#endif
}

std::optional<MpvWidget::VideoOutput> MpvWidget::parseVideoOutput(const QString &name)
{
    const QString value = name.trimmed().toLower();
    if (value == QLatin1String("opengl") || value == QLatin1String("gl") || value == QLatin1String("gpu"))
        return VideoOutput::OpenGL;
    if (value == QLatin1String("software") || value == QLatin1String("sw") || value == QLatin1String("cpu"))
        return VideoOutput::Software;
    return std::nullopt;
}

MpvWidget::VideoOutput MpvWidget::configuredVideoOutput()
{
    if (s_videoOutputOverride)
        return *s_videoOutputOverride;
    if (const auto fromEnv = parseVideoOutput(qEnvironmentVariable("TOPPLAYER_VIDEO_OUTPUT")))
        return *fromEnv;
    const QString saved = QSettings(settingsFile(), QSettings::IniFormat).value(QStringLiteral("video/output")).toString();
    return parseVideoOutput(saved).value_or(VideoOutput::OpenGL);
}

void MpvWidget::saveVideoOutput(VideoOutput output)
{
    QSettings(settingsFile(), QSettings::IniFormat)
        .setValue(QStringLiteral("video/output"),
                  output == VideoOutput::Software ? QStringLiteral("software") : QStringLiteral("opengl"));
}

void MpvWidget::overrideVideoOutput(std::optional<VideoOutput> output)
{
    s_videoOutputOverride = output;
}

MpvWidget::MpvWidget(QWidget *parent)
    : QWidget(parent)
    , m_output(configuredVideoOutput())
{
    m_mpv = mpv_create();
    if (!m_mpv)
        throw std::runtime_error("could not create mpv context");

    // Rendering happens through the render API, and all input is handled by Qt.
    mpv_set_option_string(m_mpv, "vo", "libmpv");
    // mpv's default chroma scaler (lanczos, drawn in two passes from a lookup
    // texture) leaves the whole picture black on some Mesa drivers, at random
    // from one start to the next, while the sound and the clock run on.
    // Bilinear chroma is what mpv's "fast" profile uses; the difference is
    // hard to see, as chroma is only upscaled by two.
    mpv_set_option_string(m_mpv, "cscale", "bilinear");
    // The software output has no GPU to hand decoded frames to: hardware
    // decoders copy them back to memory.
#ifdef Q_OS_MACOS
    // The Mac's one hardware decoder (VA-API and NVDEC are Linux's).
    mpv_set_option_string(m_mpv, "hwdec", m_output == VideoOutput::Software ? "videotoolbox-copy" : "videotoolbox");
#else
    mpv_set_option_string(m_mpv, "hwdec", m_output == VideoOutput::Software ? "auto-copy-safe" : "auto-safe");
#endif
    if (m_output == VideoOutput::Software)
        mpv_set_option_string(m_mpv, "sw-fast", "yes");
    // mpv stops at the end of every file, and advance() picks the next one:
    // the play queue's order is not the playlist's.
    mpv_set_option_string(m_mpv, "keep-open", "always");
    mpv_set_option_string(m_mpv, "input-default-bindings", "no");
    mpv_set_option_string(m_mpv, "input-vo-keyboard", "no");
    // The OSD is drawn by Qt; mpv only renders subtitles.
    mpv_set_option_string(m_mpv, "osd-level", "0");
    mpv_set_option_string(m_mpv, "osd-bar", "no");
    // Like PotPlayer, pick up subtitles next to the video or in a subtitle folder.
    mpv_set_option_string(m_mpv, "sub-auto", "fuzzy");
#ifdef Q_OS_MACOS
    // The Mac's file system takes "Subs" for "subs" (it keeps the case of
    // names but does not tell them apart by it): with both in the list,
    // every subtitle found there was listed twice.
    mpv_set_option_string(m_mpv, "sub-file-paths", "sub:subs:subtitles");
#else
    mpv_set_option_string(m_mpv, "sub-file-paths", "sub:subs:subtitles:Subs:Subtitles");
#endif
    // Decode with as many threads as there are cores. The demuxer cache (used
    // for streams; local files are read as they play) holds well over a
    // minute of 1080p ahead and some behind, so seeking back and forth is
    // served from memory without keeping mpv's 200 MB of packets around.
    mpv_set_option_string(m_mpv, "vd-lavc-threads", "0");
    mpv_set_option_string(m_mpv, "demuxer-max-bytes", "64MiB");
    mpv_set_option_string(m_mpv, "demuxer-max-back-bytes", "32MiB");
    mpv_set_option_string(m_mpv, "terminal", "yes");
    mpv_set_option_string(m_mpv, "msg-level", "all=warn");

    if (mpv_initialize(m_mpv) < 0)
        throw std::runtime_error("could not initialize mpv context");

    mpv_observe_property(m_mpv, 0, "media-title", MPV_FORMAT_STRING);
    for (const char *name : kObservedProperties)
        mpv_observe_property(m_mpv, 0, name, MPV_FORMAT_NODE);
    for (const char *name : kStateProperties)
        mpv_observe_property(m_mpv, 0, name, MPV_FORMAT_NODE);
    for (const char *name : kStateProperties)
        m_stateProperties.insert(QString::fromLatin1(name));
    // Errors only: to explain a video that can't be shown (a missing codec).
    mpv_request_log_messages(m_mpv, "error");
    mpv_set_wakeup_callback(m_mpv, &MpvWidget::onMpvWakeup, this);

    m_timePosTimer = new QTimer(this);
    m_timePosTimer->setSingleShot(true);
    m_timePosTimer->setInterval(kTimePosIntervalMs);
    connect(m_timePosTimer, &QTimer::timeout, this, &MpvWidget::flushTimePos);

    if (m_output == VideoOutput::Software) {
        // Painted by this widget alone: no OpenGL anywhere in the window.
        setAttribute(Qt::WA_OpaquePaintEvent);
        initializeSoftware();
    } else {
        m_surface = new MpvGlSurface(this);
        m_surface->setGeometry(rect());
        connect(m_surface, &QOpenGLWidget::frameSwapped, this, &MpvWidget::onFrameSwapped);
        // A frame that never reaches the screen is noticed even if nothing else happens.
        m_stallTimer = new QTimer(this);
        m_stallTimer->setSingleShot(true);
        m_stallTimer->setInterval(kStallMs + 100);
        connect(m_stallTimer, &QTimer::timeout, this, [this] {
            if (m_frameRequested.isValid())
                noteFrameLatency(m_frameRequested.elapsed());
        });
    }
}

MpvWidget::~MpvWidget()
{
    mpv_set_wakeup_callback(m_mpv, nullptr, nullptr);
    if (m_renderCtx)
        mpv_render_context_set_update_callback(m_renderCtx, nullptr, nullptr);
    if (m_renderThread) {
        // Let a frame being drawn finish before the context goes away.
        m_renderThread->quit();
        m_renderThread->wait();
        delete m_renderWorker;
        if (m_renderCtx)
            mpv_render_context_free(m_renderCtx);
    } else if (m_surface) {
        m_surface->makeCurrent();
        if (m_renderCtx)
            mpv_render_context_free(m_renderCtx);
        m_surface->doneCurrent();
    }
    m_renderCtx = nullptr;
    mpv_terminate_destroy(m_mpv);
}

void MpvWidget::loadFile(const QString &pathOrUrl, const QStringList &subtitles)
{
    loadFiles({pathOrUrl}, subtitles);
}

void MpvWidget::loadFiles(const QStringList &files, const QStringList &subtitles)
{
    if (files.isEmpty())
        return;
    m_pendingSubtitles = subtitles;
    const QList<QStringList> commands = replacing(queueCommands(files, QStringLiteral("replace")));

    if (!m_renderCtx) {
        m_pendingLoads.clear();
        for (const QStringList &cmd : commands)
            m_pendingLoads.append({cmd, {}});
        return;
    }
    for (const QStringList &cmd : std::as_const(commands))
        command(cmd);
}

void MpvWidget::loadStream(const QString &url, const QVariantMap &options, bool append)
{
    QVariantMap cmd{
        {QStringLiteral("name"), QStringLiteral("loadfile")},
        {QStringLiteral("url"), url},
        {QStringLiteral("flags"), append ? QStringLiteral("append-play") : QStringLiteral("replace")},
    };
    if (!options.isEmpty())
        cmd.insert(QStringLiteral("options"), options);
    if (append) {
        runOrDefer(cmd);
        return;
    }
    m_pendingSubtitles.clear();
    if (!m_renderCtx)
        m_pendingLoads.clear();
    runOrDefer(replacing({}));
    runOrDefer(cmd);
}

void MpvWidget::playFiles(const QStringList &files, int start)
{
    if (start <= 0) {
        loadFiles(files);
        return;
    }
    m_pendingSubtitles.clear();
    // Queue everything first, so the entries before `start` never begin playing.
    QList<QStringList> commands{{QStringLiteral("stop")}};
    commands.append(queueCommands(files, QStringLiteral("append")));
    start = std::min(start, static_cast<int>(files.size()) - 1);
    commands.append({QStringLiteral("playlist-play-index"), QString::number(start)});
    runOrDefer(replacing(commands));
}

void MpvWidget::loadPlaylist(const QString &path)
{
    m_pendingSubtitles.clear();
    const QList<QStringList> commands = replacing({{QStringLiteral("loadlist"), path, QStringLiteral("replace")}});
    if (!m_renderCtx)
        m_pendingLoads.clear();
    runOrDefer(commands);
}

void MpvWidget::loadTitledFiles(const QStringList &files, const QStringList &titles)
{
    if (files.isEmpty())
        return;
    // One temporary playlist carries the titles, as the original file did.
    const QString list = writeBatch(files, titles);
    if (list.isEmpty()) {
        loadFiles(files);
        return;
    }
    m_pendingSubtitles.clear();
    if (!m_renderCtx)
        m_pendingLoads.clear();
    runOrDefer(replacing({{QStringLiteral("loadlist"), list, QStringLiteral("replace")}}));
}

void MpvWidget::appendTitledFiles(const QStringList &files, const QStringList &titles)
{
    if (files.isEmpty())
        return;
    const QString list = writeBatch(files, titles);
    if (list.isEmpty()) {
        insertFiles(files);
        return;
    }
    QList<QStringList> commands{{QStringLiteral("loadlist"), list, QStringLiteral("append-play")}};
    // append-play starts an idle player: like an open, that should not be paused.
    if (!m_renderCtx || isIdle())
        commands.prepend({QStringLiteral("set"), QStringLiteral("pause"), QStringLiteral("no")});
    runOrDefer(commands);
}

void MpvWidget::restorePlaylist(const QStringList &files, int current, double resumeAt)
{
    if (files.isEmpty())
        return;
    m_pendingSubtitles.clear();
    // "append" queues without starting playback, unlike "append-play".
    QList<QStringList> commands{{QStringLiteral("stop")}};
    if (std::exchange(m_resetStart, false))
        commands.append({QStringLiteral("set"), QStringLiteral("start"), QStringLiteral("none")});
    commands.append(queueCommands(files, QStringLiteral("append")));
    current = std::clamp(current, -1, static_cast<int>(files.size()) - 1);
    m_lastPlaylistPos = current;
    // Restored paused on purpose (see resumeAt); only the ticket changes.
    if (!std::exchange(m_continueReplace, false))
        ++m_replaceTicket;
    if (resumeAt >= 0 && current >= 0) {
        // The "start" option is global; it is reset once this file has loaded,
        // or has failed to (a file deleted since, see processMpvEvents()).
        m_resetStart = true;
        m_resumeEntryId = -1;
        commands.append({QStringLiteral("set"), QStringLiteral("start"), QString::number(resumeAt, 'f', 3)});
        commands.append({QStringLiteral("set"), QStringLiteral("pause"), QStringLiteral("yes")});
        commands.append({QStringLiteral("playlist-play-index"), QString::number(current)});
    }
    runOrDefer(commands);
}

void MpvWidget::runOrDefer(const QList<QStringList> &commands)
{
    if (!m_renderCtx) {
        for (const QStringList &cmd : commands)
            m_pendingLoads.append({cmd, {}});
        return;
    }
    for (const QStringList &cmd : commands)
        command(cmd);
}

void MpvWidget::runOrDefer(const QVariantMap &cmd)
{
    if (!m_renderCtx)
        m_pendingLoads.append({{}, cmd});
    else
        command(cmd);
}

void MpvWidget::insertFiles(const QStringList &files, int row)
{
    if (files.isEmpty())
        return;
    QList<QStringList> commands = queueCommands(files, QStringLiteral("append-play"));
    // append-play starts an idle player: like an open, that should not be paused.
    if (!m_renderCtx || isIdle())
        commands.prepend({QStringLiteral("set"), QStringLiteral("pause"), QStringLiteral("no")});
    if (!m_renderCtx) {
        runOrDefer(commands);
        return;
    }
    // Commands run in order, so the appended entries are at count + i when they are moved.
    // (The count misses entries still waiting in m_commandQueue, which only
    // holds anything after hundreds of commands in a row.)
    const int count = mpvProperty(QStringLiteral("playlist-count")).toInt();
    for (const QStringList &cmd : commands)
        command(cmd);
    if (row >= 0 && row < count) {
        for (qsizetype i = 0; i < files.size(); ++i)
            command({QStringLiteral("playlist-move"), QString::number(count + i), QString::number(row + i)});
    }
}

QList<QStringList> MpvWidget::queueCommands(const QStringList &files, const QString &flag)
{
    QList<QStringList> commands;
    QString nextFlag = flag;
    const auto add = [&](const QString &name, const QString &target) {
        commands.append({name, target, nextFlag});
        // Only the first command replaces the playlist; the rest add to it.
        if (nextFlag == QLatin1String("replace"))
            nextFlag = QStringLiteral("append");
    };
    QStringList batch;
    const auto flush = [&] {
        const QString list = batch.size() > 1 ? writeBatch(batch) : QString();
        if (!list.isEmpty()) {
            add(QStringLiteral("loadlist"), list);
        } else {
            for (const QString &file : std::as_const(batch))
                add(QStringLiteral("loadfile"), file);
        }
        batch.clear();
    };
    for (const QString &file : files) {
        if (isBatchable(file)) {
            batch.append(file);
        } else {
            flush();
            add(QStringLiteral("loadfile"), file);
        }
    }
    flush();
    return commands;
}

QList<QStringList> MpvWidget::replacing(QList<QStringList> commands)
{
    if (!std::exchange(m_continueReplace, false))
        ++m_replaceTicket;
    commands.prepend({QStringLiteral("set"), QStringLiteral("pause"), QStringLiteral("no")});
    // A resume position whose file never opened must not apply to this one.
    if (std::exchange(m_resetStart, false)) {
        m_resumeEntryId = -1;
        commands.prepend({QStringLiteral("set"), QStringLiteral("start"), QStringLiteral("none")});
    }
    return commands;
}

QString MpvWidget::writeBatch(const QStringList &files, const QStringList &titles)
{
    if (!m_batchDir)
        m_batchDir = std::make_unique<QTemporaryDir>(QDir::tempPath() + QStringLiteral("/top-player-XXXXXX"));
    if (!m_batchDir->isValid())
        return {};
    const QString path = m_batchDir->filePath(QStringLiteral("queue-%1.m3u8").arg(m_nextBatch++));
    QByteArray data("#EXTM3U\n");
    for (qsizetype i = 0; i < files.size(); ++i) {
        const QString &file = files[i];
        QString title = titles.value(i);
        if (!title.isEmpty()) {
            // A line break would end the #EXTINF line early.
            title.replace(QLatin1Char('\n'), QLatin1Char(' ')).remove(QLatin1Char('\r'));
            data += "#EXTINF:-1," + title.toUtf8() + '\n';
        }
        // Relative entries would be resolved against the playlist's folder.
        const bool url = file.contains(QLatin1String("://"));
        data += (url || QDir::isAbsolutePath(file) ? file : QFileInfo(file).absoluteFilePath()).toUtf8();
        data += '\n';
    }
    QFile out(path);
    if (!out.open(QIODevice::WriteOnly | QIODevice::Truncate) || out.write(data) != data.size()) {
        out.remove();
        return {};
    }
    m_batchFiles.insert(path);
    return path;
}

void MpvWidget::addSubtitle(const QString &path)
{
    command({QStringLiteral("sub-add"), path, QStringLiteral("select")});
}

void MpvWidget::adjustVolume(double delta)
{
    command({QStringLiteral("add"), QStringLiteral("volume"), QString::number(delta)});
}

bool MpvWidget::isIdle() const
{
    // Asked live: the observed value can lag behind a just-started file.
    return mpvProperty(QStringLiteral("idle-active")).toBool();
}

void MpvWidget::play()
{
    if (isIdle()) {
        // The pause flag outlives stop; clear it so the entry doesn't start paused.
        setMpvProperty(QStringLiteral("pause"), QStringLiteral("no"));
        playIndex(std::max(m_lastPlaylistPos, 0));
        return;
    }
    // With keep-open, mpv pauses on the last frame; playing again starts over.
    if (mpvProperty(QStringLiteral("eof-reached")).toBool())
        command({QStringLiteral("seek"), QStringLiteral("0"), QStringLiteral("absolute")});
    setMpvProperty(QStringLiteral("pause"), QStringLiteral("no"));
}

void MpvWidget::pause()
{
    // Pausing while idle would make the next file start paused.
    if (!isIdle())
        setMpvProperty(QStringLiteral("pause"), QStringLiteral("yes"));
}

void MpvWidget::togglePause()
{
    if (isIdle() || mpvProperty(QStringLiteral("pause")).toBool())
        play();
    else
        pause();
}

void MpvWidget::stop()
{
    // The playlist-pos notification may still be queued; remember the live entry.
    const int pos = mpvProperty(QStringLiteral("playlist-pos")).toInt();
    if (pos >= 0)
        m_lastPlaylistPos = pos;
    command({QStringLiteral("stop"), QStringLiteral("keep-playlist")});
}

void MpvWidget::playlistNext()
{
    const int target = stepTarget(1);
    // mpv has no current entry once stopped; with nothing after the last
    // one, Next plays it again.
    if (isIdle()) {
        playIndex(target >= 0 ? target : m_lastPlaylistPos);
        return;
    }
    if (target < 0)
        return;
    // Skipping to another song means wanting to hear it, even from pause.
    const bool resume = mpvProperty(QStringLiteral("pause")).toBool();
    playIndex(target);
    if (resume)
        setMpvProperty(QStringLiteral("pause"), QStringLiteral("no"));
}

void MpvWidget::playlistPrev()
{
    const int target = stepTarget(-1);
    if (isIdle()) {
        playIndex(target >= 0 ? target : std::max(m_lastPlaylistPos, 0));
        return;
    }
    if (target < 0)
        return;
    const bool resume = mpvProperty(QStringLiteral("pause")).toBool();
    playIndex(target);
    if (resume)
        setMpvProperty(QStringLiteral("pause"), QStringLiteral("no"));
}

int MpvWidget::stepTarget(int step)
{
    if (m_stepHandler)
        return m_stepHandler(step);
    const int count = mpvProperty(QStringLiteral("playlist-count")).toInt();
    if (count <= 0)
        return -1;
    const int pos = isIdle() ? m_lastPlaylistPos : mpvProperty(QStringLiteral("playlist-pos")).toInt();
    const int target = pos + step;
    if (target >= 0 && target < count)
        return target;
    const QString loop = mpvPropertyString(QStringLiteral("loop-playlist"));
    if (loop.isEmpty() || loop == QLatin1String("no"))
        return -1;
    return target < 0 ? count - 1 : 0;
}

void MpvWidget::advance()
{
    const int target = stepTarget(1);
    // At the end, keep-open leaves the last frame showing, paused.
    if (target < 0)
        return;
    playIndex(target);
    setMpvProperty(QStringLiteral("pause"), QStringLiteral("no"));
}

bool MpvWidget::playIndex(int index)
{
    const int count = mpvProperty(QStringLiteral("playlist-count")).toInt();
    if (count <= 0)
        return false;
    command({QStringLiteral("playlist-play-index"), QString::number(std::clamp(index, 0, count - 1))});
    m_switchPending = true;
    return true;
}

void MpvWidget::command(const QStringList &args)
{
    quint64 reply = 0;
    if (args.size() > 1 && args.first() == QLatin1String("loadlist") && m_batchFiles.remove(args[1])) {
        reply = m_nextBatch++;
        m_batchReplies.insert(reply, args[1]);
    }
    m_commandQueue.append({args, {}, reply});
    sendQueuedCommands();
}

void MpvWidget::command(const QVariantMap &args)
{
    m_commandQueue.append({{}, args, 0});
    sendQueuedCommands();
}

void MpvWidget::sendQueuedCommands()
{
    // mpv reads a playlist file in a thread of its own, so commands after a
    // loadlist (playing an entry, moving the new ones) wait for it to finish.
    while (!m_commandQueue.isEmpty() && m_pendingReplies < kMaxPendingReplies && !m_awaitedBatch) {
        const QueuedCommand next = m_commandQueue.takeFirst();
        const int result = next.named.isEmpty() ? mpvCommandAsync(m_mpv, next.args, next.reply)
                                                : mpvCommandNodeAsync(m_mpv, next.named, next.reply);
        if (result >= 0) {
            ++m_pendingReplies;
            m_awaitedBatch = next.reply;
        } else if (next.reply) {
            // An invalid command; there will be no reply.
            QFile::remove(m_batchReplies.take(next.reply));
        }
    }
}

QVariant MpvWidget::mpvProperty(const QString &name) const
{
    mpv_node node;
    if (mpv_get_property(m_mpv, name.toUtf8().constData(), MPV_FORMAT_NODE, &node) < 0)
        return {};
    QVariant value = nodeToVariant(&node);
    mpv_free_node_contents(&node);
    return value;
}

QString MpvWidget::mpvPropertyString(const QString &name) const
{
    char *value = mpv_get_property_string(m_mpv, name.toUtf8().constData());
    if (!value)
        return {};
    QString result = QString::fromUtf8(value);
    mpv_free(value);
    return result;
}

void MpvWidget::setMpvProperty(const QString &name, const QString &value)
{
    // The set command parses the value like setting the property as a string.
    command({QStringLiteral("set"), name, value});
}

QList<QVariantMap> MpvWidget::tracks(const QString &type) const
{
    QList<QVariantMap> result;
    for (const QVariant &entry : mpvProperty(QStringLiteral("track-list")).toList()) {
        QVariantMap track = entry.toMap();
        if (track.value(QStringLiteral("type")).toString() == type)
            result.append(std::move(track));
    }
    return result;
}

QString MpvWidget::trackLabel(const QVariantMap &track)
{
    QString label = QStringLiteral("#%1").arg(track.value(QStringLiteral("id")).toLongLong());
    const QString title = track.value(QStringLiteral("title")).toString();
    const QString lang = track.value(QStringLiteral("lang")).toString();
    const QString codec = track.value(QStringLiteral("codec")).toString();
    if (!title.isEmpty())
        label += QStringLiteral(": ") + title;
    if (!lang.isEmpty())
        label += QStringLiteral(" [%1]").arg(lang);
    if (!codec.isEmpty())
        label += QStringLiteral(" (%1)").arg(codec);
    if (track.value(QStringLiteral("external")).toBool())
        label += QStringLiteral(" - external");
    return label;
}

QString MpvWidget::missingDecoderCodec(const QString &prefix, const QString &text)
{
    // "Failed to initialize a decoder for codec 'hevc'." from the video decoder.
    static const QRegularExpression decoderFailed(QStringLiteral("decoder for codec '([^']+)'"));
    if (prefix != QLatin1String("vd"))
        return {};
    const QRegularExpressionMatch m = decoderFailed.match(text);
    return m.hasMatch() ? m.captured(1) : QString();
}

bool MpvWidget::isSubtitleFile(const QString &path)
{
    return kSubtitleExtensions.contains(QFileInfo(path).suffix().toLower());
}

QString MpvWidget::subtitleFileFilter()
{
    QStringList patterns;
    for (const QString &ext : kSubtitleExtensions)
        patterns.append(QStringLiteral("*.") + ext);
    return tr("Subtitles (%1);;All Files (*)").arg(patterns.join(QLatin1Char(' ')));
}

void MpvWidget::initializeGl()
{
    if (m_renderCtx)
        return;
    mpv_opengl_init_params glInit{&getProcAddress, nullptr};
    std::vector<mpv_render_param> params{
        {MPV_RENDER_PARAM_API_TYPE, const_cast<char *>(MPV_RENDER_API_TYPE_OPENGL)},
        {MPV_RENDER_PARAM_OPENGL_INIT_PARAMS, &glInit},
    };

    // Hardware decoding interop needs the native display connection.
#if QT_CONFIG(xcb)
    if (auto *x11 = qGuiApp->nativeInterface<QNativeInterface::QX11Application>())
        params.push_back({MPV_RENDER_PARAM_X11_DISPLAY, x11->display()});
#endif
#if QT_VERSION >= QT_VERSION_CHECK(6, 5, 0) && QT_CONFIG(wayland)
    if (auto *wayland = qGuiApp->nativeInterface<QNativeInterface::QWaylandApplication>())
        params.push_back({MPV_RENDER_PARAM_WL_DISPLAY, wayland->display()});
#endif
    params.push_back({MPV_RENDER_PARAM_INVALID, nullptr});

    if (mpv_render_context_create(&m_renderCtx, m_mpv, params.data()) < 0)
        throw std::runtime_error("failed to initialize mpv GL context");

    mpv_render_context_set_update_callback(m_renderCtx, &MpvWidget::onMpvRenderUpdate, this);

    m_glRenderer = QString::fromLatin1(
        reinterpret_cast<const char *>(m_surface->context()->functions()->glGetString(GL_RENDERER)));
    // OpenGL drawn by the CPU (no GPU driver, a virtual machine): the cheap scalers.
    static const QRegularExpression softwareGl(QStringLiteral("llvmpipe|softpipe|swrast|software"),
                                               QRegularExpression::CaseInsensitiveOption);
    if (softwareGl.match(m_glRenderer).hasMatch()) {
        setMpvProperty(QStringLiteral("scale"), QStringLiteral("bilinear"));
        setMpvProperty(QStringLiteral("dscale"), QStringLiteral("bilinear"));
        setMpvProperty(QStringLiteral("dither"), QStringLiteral("no"));
    }
    runPendingLoads();
}

void MpvWidget::runPendingLoads()
{
    for (const QueuedCommand &cmd : std::exchange(m_pendingLoads, {})) {
        if (cmd.named.isEmpty())
            command(cmd.args);
        else
            command(cmd.named);
    }
}

void MpvWidget::initializeSoftware()
{
    std::vector<mpv_render_param> params{
        {MPV_RENDER_PARAM_API_TYPE, const_cast<char *>(MPV_RENDER_API_TYPE_SW)},
        {MPV_RENDER_PARAM_INVALID, nullptr},
    };
    if (mpv_render_context_create(&m_renderCtx, m_mpv, params.data()) < 0)
        throw std::runtime_error("failed to initialize mpv software renderer");
    mpv_render_context_set_update_callback(m_renderCtx, &MpvWidget::onMpvRenderUpdate, this);

    // mpv waits for each frame's display time while drawing it: off the GUI thread.
    m_renderThread = new QThread(this);
    m_renderThread->setObjectName(QStringLiteral("mpv-sw-render"));
    m_renderWorker = new QObject;
    m_renderWorker->moveToThread(m_renderThread);
    m_renderThread->start();
    runPendingLoads();
}

void MpvWidget::requestSoftwareFrame()
{
    if (!m_renderCtx || m_idle || !isVisible()) {
        update();
        return;
    }
    if (m_frameBusy) {
        m_frameDirty = true;
        return;
    }
    m_frameBusy = true;
    QSize size = (QSizeF(this->size()) * devicePixelRatioF()).toSize().expandedTo(QSize(16, 16));
    const qint64 pixels = qint64(size.width()) * size.height();
    if (pixels > kMaxSoftwarePixels)
        size = (QSizeF(size) * std::sqrt(double(kMaxSoftwarePixels) / double(pixels))).toSize();
    mpv_render_context *ctx = m_renderCtx;
    QMetaObject::invokeMethod(m_renderWorker, [this, ctx, size] {
        // Rows of a multiple of 64 bytes, as mpv prefers.
        const int alignedWidth = (size.width() + 15) & ~15;
        QImage image(alignedWidth, size.height(), QImage::Format_RGB32);
        if (image.isNull()) {
            // Out of memory: let the next frame try again.
            QMetaObject::invokeMethod(this, [this] { onSoftwareFrame({}); }, Qt::QueuedConnection);
            return;
        }
        int surfaceSize[2] = {size.width(), size.height()};
        size_t stride = static_cast<size_t>(image.bytesPerLine());
        char format[] = "bgr0";
        mpv_render_param params[]{
            {MPV_RENDER_PARAM_SW_SIZE, surfaceSize},
            {MPV_RENDER_PARAM_SW_FORMAT, format},
            {MPV_RENDER_PARAM_SW_STRIDE, &stride},
            {MPV_RENDER_PARAM_SW_POINTER, image.bits()},
            {MPV_RENDER_PARAM_INVALID, nullptr},
        };
        mpv_render_context_render(ctx, params);
        // The fourth byte is left undefined; Qt expects it opaque.
        for (int y = 0; y < size.height(); ++y) {
            auto *line = reinterpret_cast<quint32 *>(image.scanLine(y));
            for (int x = 0; x < size.width(); ++x)
                line[x] |= 0xFF000000u;
        }
        image = image.copy(0, 0, size.width(), size.height());
        QMetaObject::invokeMethod(this, [this, image] { onSoftwareFrame(image); }, Qt::QueuedConnection);
    }, Qt::QueuedConnection);
}

void MpvWidget::onSoftwareFrame(const QImage &frame)
{
    m_frameBusy = false;
    if (!m_idle && !frame.isNull())
        m_frame = frame;
    update();
    if (std::exchange(m_frameDirty, false))
        requestSoftwareFrame();
}

QImage MpvWidget::grabFrame()
{
    if (m_surface)
        return m_surface->grabFramebuffer();
    if (m_idle || m_frame.isNull()) {
        QImage blank(size().expandedTo(QSize(1, 1)), QImage::Format_RGB32);
        blank.fill(palette().color(QPalette::Window));
        return blank;
    }
    return m_frame;
}

void MpvWidget::paintEvent(QPaintEvent *)
{
    if (m_surface)
        return;
    QPainter p(this);
    if (m_idle || m_frame.isNull()) {
        // Nothing is loaded: the skin's background instead of the last frame.
        p.fillRect(rect(), palette().color(QPalette::Window));
        return;
    }
    p.setRenderHint(QPainter::SmoothPixmapTransform);
    p.drawImage(rect(), m_frame);
}

void MpvWidget::resizeEvent(QResizeEvent *event)
{
    QWidget::resizeEvent(event);
    if (m_surface)
        m_surface->setGeometry(rect());
    else
        requestSoftwareFrame();
}

void MpvWidget::repaintVideo()
{
    if (m_surface)
        m_surface->update();
    else
        requestSoftwareFrame();
}

bool MpvWidget::windowInFront() const
{
    const QWidget *top = window();
    const QWindow *handle = top->windowHandle();
    return top->isActiveWindow() && !top->isMinimized() && handle && handle->isExposed();
}

void MpvWidget::noteFrameLatency(qint64 ms)
{
    m_frameRequested.invalidate();
    m_stallTimer->stop();
    if (ms < kStallMs || m_stallReported || m_idle || !windowInFront())
        return;
    if (++m_slowFrames >= kStallFrames) {
        m_stallReported = true;
        Q_EMIT renderStalled();
    }
}

void MpvWidget::paintGl()
{
    if (!m_renderCtx)
        return;

    QOpenGLFunctions *gl = m_surface->context()->functions();
    if (m_idle) {
        // Nothing is loaded: show the skin's background instead of the last frame.
        const QColor background = palette().color(QPalette::Window);
        gl->glClearColor(background.redF(), background.greenF(), background.blueF(), 1);
        gl->glClear(GL_COLOR_BUFFER_BIT);
        return;
    }

    const qreal dpr = m_surface->devicePixelRatioF();
    mpv_opengl_fbo fbo{
        static_cast<int>(m_surface->defaultFramebufferObject()),
        static_cast<int>(m_surface->width() * dpr),
        static_cast<int>(m_surface->height() * dpr),
        0,
    };
    int flipY = 1;
    mpv_render_param params[]{
        {MPV_RENDER_PARAM_OPENGL_FBO, &fbo},
        {MPV_RENDER_PARAM_FLIP_Y, &flipY},
        {MPV_RENDER_PARAM_INVALID, nullptr},
    };
    mpv_render_context_render(m_renderCtx, params);

    // mpv may leave the framebuffer's alpha channel at 0 under the video. Qt
    // blends this widget's texture when composing the window (e.g. with
    // overlays on top), which would then drop the video and keep only
    // subtitles, so force the alpha channel to opaque. mpv leaves framebuffer
    // 0 bound, which is not this widget's (and on macOS is no framebuffer at
    // all: clearing it only raised an error for mpv to report later).
    gl->glBindFramebuffer(GL_FRAMEBUFFER, m_surface->defaultFramebufferObject());
    gl->glColorMask(GL_FALSE, GL_FALSE, GL_FALSE, GL_TRUE);
    gl->glClearColor(0, 0, 0, 1);
    gl->glClear(GL_COLOR_BUFFER_BIT);
    gl->glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
}

void MpvWidget::onFrameSwapped()
{
    // Lets mpv time its frames against the real presentation.
    if (m_renderCtx && !m_idle)
        mpv_render_context_report_swap(m_renderCtx);
    if (m_frameRequested.isValid())
        noteFrameLatency(m_frameRequested.elapsed());
}

void MpvWidget::processMpvEvents()
{
    while (m_mpv) {
        mpv_event *event = mpv_wait_event(m_mpv, 0);
        if (event->event_id == MPV_EVENT_NONE)
            break;

        switch (event->event_id) {
        case MPV_EVENT_PROPERTY_CHANGE: {
            auto *prop = static_cast<mpv_event_property *>(event->data);
            const QString name = QString::fromUtf8(prop->name);
            if (name == QLatin1String("media-title")) {
                QString title;
                if (prop->format == MPV_FORMAT_STRING && prop->data)
                    title = QString::fromUtf8(*static_cast<char **>(prop->data));
                Q_EMIT titleChanged(title);
            } else {
                const QVariant value = prop->format == MPV_FORMAT_NODE
                    ? nodeToVariant(static_cast<mpv_node *>(prop->data))
                    : QVariant();
                if (name == QLatin1String("idle-active")) {
                    m_idle = value.toBool();
                    if (m_idle)
                        m_frame = {};
                    repaintVideo();
                } else if (name == QLatin1String("playlist-pos") && value.toInt() >= 0) {
                    m_lastPlaylistPos = value.toInt();
                } else if (name == QLatin1String("eof-reached") && value.toBool()) {
                    // A loop-file never gets here: mpv starts it over itself.
                    // Nor does a file the user just skipped away from.
                    if (!m_switchPending && mpvProperty(QStringLiteral("eof-reached")).toBool())
                        advance();
                } else if (name == QLatin1String("time-pos")) {
                    m_timePos = value;
                    m_timePosPending = true;
                    // The first report after a pause goes out at once; the
                    // rest at most every kTimePosIntervalMs.
                    if (!m_timePosTimer->isActive()) {
                        flushTimePos();
                        m_timePosTimer->start();
                    }
                    break;
                }
                Q_EMIT propertyUpdated(name, value);
                if (!m_stateProperties.contains(name)) {
                    // mpv reports every observed property once on startup; that is not a change.
                    if (!m_initializedProperties.contains(name))
                        m_initializedProperties.insert(name);
                    else if (value.isValid())
                        Q_EMIT propertyChanged(name, value);
                }
            }
            break;
        }
        case MPV_EVENT_COMMAND_REPLY:
            --m_pendingReplies;
            // mpv has read the temporary playlist.
            if (const QString batch = m_batchReplies.take(event->reply_userdata); !batch.isEmpty())
                QFile::remove(batch);
            if (event->reply_userdata == m_awaitedBatch)
                m_awaitedBatch = 0;
            sendQueuedCommands();
            break;
        case MPV_EVENT_START_FILE:
            // The first entry to start after a restore is the resumed one.
            if (m_resetStart && m_resumeEntryId < 0)
                m_resumeEntryId = static_cast<const mpv_event_start_file *>(event->data)->playlist_entry_id;
            m_switchPending = false;
            flushTimePos();
            m_fileLoaded = false;
            m_audioOnly = false;
            m_seeking = false;
            m_awaitingVideoSize = true;
            Q_EMIT fileStarted();
            break;
        case MPV_EVENT_END_FILE: {
            const auto *end = static_cast<const mpv_event_end_file *>(event->data);
            // The file's decoders and buffers are gone: give their memory back.
            MemoryUsage::releaseFreed();
            // The resumed entry ended before it loaded (deleted or unreadable
            // since the last run): its position would apply to the next file
            // opened, which may be shorter and would then end at once.
            if (m_resetStart && end->playlist_entry_id == m_resumeEntryId) {
                m_resetStart = false;
                m_resumeEntryId = -1;
                setMpvProperty(QStringLiteral("start"), QStringLiteral("none"));
            }
            if (end->reason != MPV_END_FILE_REASON_ERROR)
                break;
            // The entry is still in the playlist; "path" was never set for it.
            QString path;
            for (const QVariant &entry : mpvProperty(QStringLiteral("playlist")).toList()) {
                const QVariantMap map = entry.toMap();
                if (map.value(QStringLiteral("id")).toLongLong() == end->playlist_entry_id) {
                    path = map.value(QStringLiteral("filename")).toString();
                    break;
                }
            }
            // mpv moves on to the following entry by itself; the step handler
            // may want another. Sent first, so that a replacement made for the
            // failure (another source of a stream) comes after it and wins.
            // Not if another entry was asked for meanwhile: the failure is
            // then mpv giving up on this one to play that.
            const int count = mpvProperty(QStringLiteral("playlist-count")).toInt();
            const int pos = mpvProperty(QStringLiteral("playlist-pos")).toInt();
            const qint64 posId = mpvProperty(QStringLiteral("playlist/%1/id").arg(pos)).toLongLong();
            if (m_stepHandler && !m_switchPending && posId == end->playlist_entry_id && ++m_failedInARow < count)
                advance();
            Q_EMIT fileFailed(path, QString::fromUtf8(mpv_error_string(end->error)));
            break;
        }
        case MPV_EVENT_FILE_LOADED: {
            m_fileLoaded = true;
            m_failedInARow = 0;
            // Cover art (embedded or a cover file next to it) shows up as an
            // "albumart" video track; it doesn't make a file a video.
            bool hasAudio = false;
            bool hasVideo = false;
            for (const QVariant &entry : mpvProperty(QStringLiteral("track-list")).toList()) {
                const QVariantMap track = entry.toMap();
                const QString type = track.value(QStringLiteral("type")).toString();
                if (type == QLatin1String("audio"))
                    hasAudio = true;
                else if (type == QLatin1String("video") && !track.value(QStringLiteral("albumart")).toBool())
                    hasVideo = true;
            }
            m_audioOnly = hasAudio && !hasVideo;
            if (std::exchange(m_resetStart, false)) {
                m_resumeEntryId = -1;
                setMpvProperty(QStringLiteral("start"), QStringLiteral("none"));
            }
            for (const QString &subtitle : std::exchange(m_pendingSubtitles, {}))
                addSubtitle(subtitle);
            Q_EMIT fileLoaded();
            break;
        }
        case MPV_EVENT_LOG_MESSAGE: {
            const auto *msg = static_cast<const mpv_event_log_message *>(event->data);
            if (QString::fromUtf8(msg->prefix).startsWith(QLatin1String("ytdl"))
                && YtDlpOptions::isBotCheck(QString::fromUtf8(msg->text)))
                Q_EMIT streamBotCheck();
            const QString codec = missingDecoderCodec(QString::fromUtf8(msg->prefix), QString::fromUtf8(msg->text));
            if (!codec.isEmpty() && !m_reportedCodecs.contains(codec)) {
                m_reportedCodecs.insert(codec);
                Q_EMIT videoDecodeFailed(codec, QString::fromUtf8(msg->text).trimmed());
            }
            break;
        }
        case MPV_EVENT_SEEK:
            m_seeking = m_fileLoaded;
            break;
        case MPV_EVENT_VIDEO_RECONFIG:
            if (m_awaitingVideoSize && !m_audioOnly) {
                const QSize size(mpvProperty(QStringLiteral("dwidth")).toInt(),
                                 mpvProperty(QStringLiteral("dheight")).toInt());
                if (!size.isEmpty()) {
                    m_awaitingVideoSize = false;
                    Q_EMIT videoSizeKnown(size);
                }
            }
            break;
        case MPV_EVENT_PLAYBACK_RESTART:
            // Show where a seek landed without waiting for the next tick.
            flushTimePos();
            if (m_seeking) {
                m_seeking = false;
                Q_EMIT seeked();
            }
            break;
        default:
            break;
        }
    }
}

void MpvWidget::flushTimePos()
{
    if (!std::exchange(m_timePosPending, false))
        return;
    Q_EMIT propertyUpdated(QStringLiteral("time-pos"), m_timePos);
}

void MpvWidget::onRenderUpdate()
{

    if (!m_surface) {
        requestSoftwareFrame();
        return;
    }
    // Watch for the frame to reach the screen (see renderStalled()).
    if (!m_frameRequested.isValid() && !m_idle && !m_stallReported && windowInFront()) {
        m_frameRequested.start();
        m_stallTimer->start();
    }
    m_surface->update();
}

void MpvWidget::onMpvWakeup(void *ctx)
{
    // Called from an mpv thread: hop back onto the GUI thread.
    QMetaObject::invokeMethod(static_cast<MpvWidget *>(ctx), "processMpvEvents", Qt::QueuedConnection);
}

void MpvWidget::onMpvRenderUpdate(void *ctx)
{
    QMetaObject::invokeMethod(static_cast<MpvWidget *>(ctx), "onRenderUpdate", Qt::QueuedConnection);
}
