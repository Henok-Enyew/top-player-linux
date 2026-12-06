#pragma once

#include <QImage>
#include <QObject>
#include <QVariantMap>

class MpvWidget;
class QTimer;

// On macOS, what MprisService is on Linux, and a little more: while a video
// plays the screen stays on, and while anything plays the Mac does not go to
// sleep by itself. It tells the system what is
// playing (MPNowPlayingInfoCenter: Control Center, the menu bar's Now
// Playing, the lock screen) and takes the system's commands
// (MPRemoteCommandCenter: the keyboard's media keys, headphone buttons, and
// Control Center's buttons and scrubber), whichever app has the focus.
// Compiled on macOS only.
class MacNowPlaying : public QObject
{
    Q_OBJECT

public:
    enum class Command { Play, Pause, TogglePlayPause, Stop, Next, Previous };

    explicit MacNowPlaying(MpvWidget *mpv, QObject *parent = nullptr);
    ~MacNowPlaying() override;

    // The cover shown beside the title; a null image for none.
    void setArtwork(const QImage &image);

    // What the system's commands do (they arrive on the player's thread).
    void run(Command command);
    void seekTo(double seconds);

    // What the system was last told, for tests and tests/playcheck: "state"
    // ("playing", "paused" or "stopped") and, unless stopped, "title",
    // "artist", "album", "duration", "position", "rate", "video", "artwork",
    // "canGoNext", "canGoPrevious" and "canSeek". Always "awake": what the
    // Mac is kept from while this plays ("video": the screen stays on;
    // "audio": it does not go to sleep by itself; "no").
    QVariantMap published() const { return m_published; }

private:
    struct Native;

    // As MprisService has them.
    bool canPlay() const;
    bool canGoNext() const;
    bool canSeek() const;
    // Tells the system the state as it is now, once for any number of
    // changes in a row.
    void schedulePublish();
    void publish();

    MpvWidget *m_mpv;
    Native *m_native;
    QTimer *m_publishTimer;
    QVariantMap m_published;
};
