#include "MacNowPlaying.h"
#include "MpvWidget.h"

#include <QCoreApplication>
#include <QPointer>
#include <QTimer>

#import <AppKit/AppKit.h>
#import <MediaPlayer/MediaPlayer.h>

#include <algorithm>
#include <functional>

namespace {

// The system calls its handlers on a thread of its choosing, long after they
// were registered; the player lives on Qt's. Everything a handler needs is
// passed here by value, so the handler's block holds copies of its own.
void onPlayerThread(const QPointer<MacNowPlaying> &player, const std::function<void(MacNowPlaying *)> &action)
{
    QMetaObject::invokeMethod(
        qApp,
        [player, action] {
            if (player)
                action(player.data());
        },
        Qt::QueuedConnection);
}

id handle(MPRemoteCommand *command, QPointer<MacNowPlaying> player, MacNowPlaying::Command what)
{
    return [command addTargetWithHandler:^MPRemoteCommandHandlerStatus(MPRemoteCommandEvent *) {
        onPlayerThread(player, [what](MacNowPlaying *target) { target->run(what); });
        return MPRemoteCommandHandlerStatusSuccess;
    }];
}

// What the Mac is asked to hold off while something plays. A video keeps
// the screen on. Anything playing keeps the Mac from going to sleep by
// itself, and the player out of App Nap (in the background its timers would
// be held back: the lyrics, the position it saves).
enum class Awake { No, ForAudio, ForVideo };

void stayAwake(Awake wanted)
{
    static Awake held = Awake::No;
    static id<NSObject> activity = nil;
    if (wanted == held)
        return;
    if (activity) {
        [NSProcessInfo.processInfo endActivity:activity];
        activity = nil;
    }
    held = wanted;
    if (wanted == Awake::No)
        return;
    NSActivityOptions options = NSActivityUserInitiated;
    if (wanted == Awake::ForVideo)
        options |= NSActivityIdleDisplaySleepDisabled;
    activity = [NSProcessInfo.processInfo beginActivityWithOptions:options
                                                            reason:wanted == Awake::ForVideo ? @"Playing a video" : @"Playing audio"];
}

// Control Center's scrubber.
id handleScrubbing(MPRemoteCommand *command, QPointer<MacNowPlaying> player)
{
    return [command addTargetWithHandler:^MPRemoteCommandHandlerStatus(MPRemoteCommandEvent *event) {
        const double seconds = static_cast<MPChangePlaybackPositionCommandEvent *>(event).positionTime;
        onPlayerThread(player, [seconds](MacNowPlaying *target) { target->seekTo(seconds); });
        return MPRemoteCommandHandlerStatusSuccess;
    }];
}

} // namespace

// The handlers registered with the system (to take them back), and the cover
// in the form it wants.
struct MacNowPlaying::Native
{
    NSMutableArray<NSArray *> *targets = [NSMutableArray array];
    MPMediaItemArtwork *artwork = nil;
};

MacNowPlaying::MacNowPlaying(MpvWidget *mpv, QObject *parent)
    : QObject(parent)
    , m_mpv(mpv)
    , m_native(new Native)
    , m_publishTimer(new QTimer(this))
{
    m_publishTimer->setSingleShot(true);
    m_publishTimer->setInterval(0);
    connect(m_publishTimer, &QTimer::timeout, this, &MacNowPlaying::publish);

    MPRemoteCommandCenter *center = MPRemoteCommandCenter.sharedCommandCenter;
    const struct
    {
        MPRemoteCommand *command;
        Command what;
    } commands[]{
        {center.playCommand, Command::Play},
        {center.pauseCommand, Command::Pause},
        {center.togglePlayPauseCommand, Command::TogglePlayPause},
        {center.stopCommand, Command::Stop},
        {center.nextTrackCommand, Command::Next},
        {center.previousTrackCommand, Command::Previous},
    };
    for (const auto &entry : commands)
        [m_native->targets addObject:@[entry.command, handle(entry.command, this, entry.what)]];
    [m_native->targets addObject:@[center.changePlaybackPositionCommand,
                                   handleScrubbing(center.changePlaybackPositionCommand, this)]];

    connect(m_mpv, &MpvWidget::propertyUpdated, this, [this](const QString &name) {
        static const QStringList shown{QStringLiteral("pause"),    QStringLiteral("idle-active"), QStringLiteral("duration"),
                                       QStringLiteral("playlist"), QStringLiteral("playlist-pos"), QStringLiteral("metadata"),
                                       QStringLiteral("speed")};
        if (shown.contains(name))
            schedulePublish();
    });
    connect(m_mpv, &MpvWidget::titleChanged, this, &MacNowPlaying::schedulePublish);
    connect(m_mpv, &MpvWidget::fileLoaded, this, &MacNowPlaying::schedulePublish);
    // The system counts the position on by itself from what it was last told.
    connect(m_mpv, &MpvWidget::seeked, this, &MacNowPlaying::schedulePublish);
    schedulePublish();
}

MacNowPlaying::~MacNowPlaying()
{
    for (NSArray *pair in m_native->targets)
        [static_cast<MPRemoteCommand *>(pair[0]) removeTarget:pair[1]];
    MPNowPlayingInfoCenter.defaultCenter.nowPlayingInfo = nil;
    MPNowPlayingInfoCenter.defaultCenter.playbackState = MPNowPlayingPlaybackStateStopped;
    stayAwake(Awake::No);
    delete m_native;
}

void MacNowPlaying::setArtwork(const QImage &image)
{
    m_native->artwork = nil;
    if (!image.isNull()) {
        CGImageRef cgImage = image.convertToFormat(QImage::Format_ARGB32_Premultiplied).toCGImage();
        if (cgImage) {
            NSImage *picture = [[NSImage alloc] initWithCGImage:cgImage size:NSMakeSize(image.width(), image.height())];
            CGImageRelease(cgImage);
            m_native->artwork = [[MPMediaItemArtwork alloc] initWithBoundsSize:picture.size
                                                                requestHandler:^NSImage *(CGSize) {
                                                                    return picture;
                                                                }];
        }
    }
    schedulePublish();
}

void MacNowPlaying::run(Command command)
{
    switch (command) {
    case Command::Play:
        m_mpv->play();
        break;
    case Command::Pause:
        m_mpv->pause();
        break;
    case Command::TogglePlayPause:
        m_mpv->togglePause();
        break;
    case Command::Stop:
        m_mpv->stop();
        break;
    case Command::Next:
        m_mpv->playlistNext();
        break;
    case Command::Previous:
        m_mpv->playlistPrev();
        break;
    }
}

void MacNowPlaying::seekTo(double seconds)
{
    if (!canSeek())
        return;
    m_mpv->command({QStringLiteral("seek"), QString::number(std::max(0.0, seconds), 'f', 3), QStringLiteral("absolute")});
}

bool MacNowPlaying::canPlay() const
{
    return m_mpv->mpvProperty(QStringLiteral("playlist-count")).toInt() > 0;
}

bool MacNowPlaying::canGoNext() const
{
    const int count = m_mpv->mpvProperty(QStringLiteral("playlist-count")).toInt();
    return count > 1 || (count > 0 && m_mpv->isIdle());
}

bool MacNowPlaying::canSeek() const
{
    return !m_mpv->isIdle() && m_mpv->mpvProperty(QStringLiteral("seekable")).toBool();
}

void MacNowPlaying::schedulePublish()
{
    if (!m_publishTimer->isActive())
        m_publishTimer->start();
}

void MacNowPlaying::publish()
{
    MPRemoteCommandCenter *commands = MPRemoteCommandCenter.sharedCommandCenter;
    const bool playable = canPlay();
    const bool next = canGoNext();
    const bool seekable = canSeek();
    commands.playCommand.enabled = playable;
    commands.pauseCommand.enabled = playable;
    commands.togglePlayPauseCommand.enabled = playable;
    commands.stopCommand.enabled = playable;
    commands.nextTrackCommand.enabled = next;
    commands.previousTrackCommand.enabled = next;
    commands.changePlaybackPositionCommand.enabled = seekable;

    MPNowPlayingInfoCenter *center = MPNowPlayingInfoCenter.defaultCenter;
    if (m_mpv->isIdle()) {
        center.nowPlayingInfo = nil;
        center.playbackState = MPNowPlayingPlaybackStateStopped;
        stayAwake(Awake::No);
        m_published = {{QStringLiteral("state"), QStringLiteral("stopped")},
                       {QStringLiteral("canGoNext"), next},
                       {QStringLiteral("awake"), QStringLiteral("no")}};
        return;
    }

    const bool paused = m_mpv->mpvProperty(QStringLiteral("pause")).toBool();
    const double speed = m_mpv->mpvProperty(QStringLiteral("speed")).toDouble();
    const double duration = m_mpv->mpvProperty(QStringLiteral("duration")).toDouble();
    const double position = std::max(0.0, m_mpv->mpvProperty(QStringLiteral("time-pos")).toDouble());
    const QString title = m_mpv->mpvPropertyString(QStringLiteral("media-title"));
    QString artist, album;
    const QVariantMap tags = m_mpv->mpvProperty(QStringLiteral("metadata")).toMap();
    for (auto it = tags.cbegin(); it != tags.cend(); ++it) {
        const QString key = it.key().toLower();
        if (key == QLatin1String("artist"))
            artist = it.value().toString();
        else if (key == QLatin1String("album"))
            album = it.value().toString();
    }
    const bool video = !m_mpv->isAudioOnly();

    NSMutableDictionary<NSString *, id> *info = [NSMutableDictionary dictionary];
    info[MPMediaItemPropertyTitle] = title.toNSString();
    if (!artist.isEmpty())
        info[MPMediaItemPropertyArtist] = artist.toNSString();
    if (!album.isEmpty())
        info[MPMediaItemPropertyAlbumTitle] = album.toNSString();
    if (duration > 0)
        info[MPMediaItemPropertyPlaybackDuration] = @(duration);
    else
        info[MPNowPlayingInfoPropertyIsLiveStream] = @YES; // a radio station, live TV
    info[MPNowPlayingInfoPropertyElapsedPlaybackTime] = @(position);
    // The system moves the position on at this rate until told otherwise.
    info[MPNowPlayingInfoPropertyPlaybackRate] = @(paused ? 0.0 : speed);
    info[MPNowPlayingInfoPropertyDefaultPlaybackRate] = @(1.0);
    info[MPNowPlayingInfoPropertyMediaType] = @(video ? MPNowPlayingInfoMediaTypeVideo : MPNowPlayingInfoMediaTypeAudio);
    if (m_native->artwork)
        info[MPMediaItemPropertyArtwork] = m_native->artwork;
    center.nowPlayingInfo = info;
    center.playbackState = paused ? MPNowPlayingPlaybackStatePaused : MPNowPlayingPlaybackStatePlaying;
    const Awake awake = paused ? Awake::No : video ? Awake::ForVideo : Awake::ForAudio;
    stayAwake(awake);

    m_published = {
        {QStringLiteral("state"), paused ? QStringLiteral("paused") : QStringLiteral("playing")},
        {QStringLiteral("title"), title},
        {QStringLiteral("artist"), artist},
        {QStringLiteral("album"), album},
        {QStringLiteral("duration"), duration},
        {QStringLiteral("position"), position},
        {QStringLiteral("rate"), paused ? 0.0 : speed},
        {QStringLiteral("video"), video},
        {QStringLiteral("artwork"), m_native->artwork != nil},
        {QStringLiteral("canGoNext"), next},
        {QStringLiteral("canGoPrevious"), next},
        {QStringLiteral("canSeek"), seekable},
        {QStringLiteral("awake"),
         awake == Awake::ForVideo ? QStringLiteral("video") : awake == Awake::ForAudio ? QStringLiteral("audio") : QStringLiteral("no")},
    };
}
