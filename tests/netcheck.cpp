// Dev tool, not a test: tries the player's online features against the real
// services, with the player's own code, and prints what came back as JSON.
// For checking a build by numbers. It needs the network, opens no window and
// plays nothing.
//
//   netcheck [--download DIR]
//
// It searches YouTube (yt-dlp) and Spotify (Deezer's catalog, without the
// user's own Spotify credentials), looks up lyrics and subtitles, and loads
// one country's radio stations and TV channels. With --download it also
// saves one short video into DIR, once as MP3 and once as video (yt-dlp with
// its JavaScript runtime, and ffmpeg).
//
// The tools are found as the player finds them: beside the program if it is
// in an app that carries them (Contents/Helpers), on $PATH otherwise.

#include "HostTools.h"
#include "LyricsClient.h"
#include "MediaDownloader.h"
#include "MediaSearch.h"
#include "PodnapisiClient.h"
#include "StreamCatalog.h"
#include "SubtitleSearch.h"

#include <QApplication>
#include <QCommandLineParser>
#include <QDir>
#include <QEventLoop>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSslSocket>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QTimer>

#include <cstdio>
#include <functional>

namespace {

// Runs `start`, which is to call `done` when its answer is in; false if
// that takes longer than `seconds`.
bool answered(int seconds, const std::function<void(const std::function<void()> &done)> &start)
{
    QEventLoop loop;
    bool inTime = false;
    QTimer limit;
    limit.setSingleShot(true);
    QObject::connect(&limit, &QTimer::timeout, &loop, &QEventLoop::quit);
    limit.start(seconds * 1000);
    start([&] {
        inTime = true;
        loop.quit();
    });
    if (!inTime)
        loop.exec();
    return inTime;
}

QJsonObject youtubeSearch()
{
    MediaSearch search;
    QJsonObject told;
    bool started = false;
    const bool inTime = answered(60, [&](const std::function<void()> &done) {
        QObject::connect(&search, &MediaSearch::finished, &search, [&told, done](const MediaSearch::Page &page) {
            told.insert(QStringLiteral("results"), int(page.results.size()));
            told.insert(QStringLiteral("first"), page.results.isEmpty() ? QString() : page.results.constFirst().displayName());
            told.insert(QStringLiteral("error"), page.errorText);
            done();
        });
        started = search.searchYouTube(QStringLiteral("big buck bunny"), 5);
        if (!started)
            done();
    });
    told.insert(QStringLiteral("yt-dlp-found"), started);
    told.insert(QStringLiteral("answered"), inTime);
    return told;
}

QJsonObject spotifySearch()
{
    MediaSearch search;
    QJsonObject told;
    const bool inTime = answered(40, [&](const std::function<void()> &done) {
        QObject::connect(&search, &MediaSearch::finished, &search, [&told, done](const MediaSearch::Page &page) {
            told.insert(QStringLiteral("results"), int(page.results.size()));
            told.insert(QStringLiteral("first"), page.results.isEmpty() ? QString() : page.results.constFirst().displayName());
            told.insert(QStringLiteral("notice"), page.notice);
            told.insert(QStringLiteral("error"), page.errorText);
            done();
        });
        search.searchSpotify(QStringLiteral("daft punk get lucky"), {MediaSearch::Kind::Track});
    });
    told.insert(QStringLiteral("answered"), inTime);
    return told;
}

QJsonObject lyrics()
{
    LyricsClient client;
    QJsonObject told;
    const bool inTime = answered(40, [&](const std::function<void()> &done) {
        QObject::connect(&client, &LyricsClient::searchFinished, &client, [&told, done](const QList<LyricsClient::Result> &results) {
            told.insert(QStringLiteral("results"), int(results.size()));
            if (!results.isEmpty()) {
                told.insert(QStringLiteral("first"), results.constFirst().artist + QStringLiteral(" - ") + results.constFirst().title);
                told.insert(QStringLiteral("source"), results.constFirst().source);
                told.insert(QStringLiteral("timed"), results.constFirst().isSynced());
            }
            done();
        });
        QObject::connect(&client, &LyricsClient::failed, &client, [&told, done](const QString &message) {
            told.insert(QStringLiteral("error"), message);
            done();
        });
        LyricsClient::Query query;
        query.title = QStringLiteral("Bohemian Rhapsody");
        query.artist = QStringLiteral("Queen");
        client.search(query);
    });
    told.insert(QStringLiteral("answered"), inTime);
    return told;
}

QJsonObject subtitles(const QString &folder)
{
    PodnapisiClient client;
    QJsonObject told;
    QList<SubtitleResult> found;
    bool inTime = answered(40, [&](const std::function<void()> &done) {
        QObject::connect(&client, &PodnapisiClient::searchFinished, &client, [&, done](const QList<SubtitleResult> &results) {
            found = results;
            told.insert(QStringLiteral("results"), int(results.size()));
            if (!results.isEmpty())
                told.insert(QStringLiteral("first"), results.constFirst().fileName + QStringLiteral(" [")
                                                         + results.constFirst().language + QLatin1Char(']'));
            done();
        });
        QObject::connect(&client, &PodnapisiClient::failed, &client, [&told, done](const QString &message) {
            told.insert(QStringLiteral("error"), message);
            done();
        });
        SubtitleQuery query;
        query.text = QStringLiteral("Big Buck Bunny");
        query.languages = {QStringLiteral("en")};
        client.search(query);
    });
    told.insert(QStringLiteral("answered"), inTime);
    if (found.isEmpty() || folder.isEmpty())
        return told;
    // And one of them fetched, as picking it in the dialog does.
    const QString path = QDir(folder).filePath(QStringLiteral("subtitle.") + (found.constFirst().format.isEmpty()
                                                                                  ? QStringLiteral("srt")
                                                                                  : found.constFirst().format));
    PodnapisiClient fetcher;
    inTime = answered(40, [&](const std::function<void()> &done) {
        QObject::connect(&fetcher, &PodnapisiClient::downloadFinished, &fetcher, [&told, done](const QString &saved) {
            told.insert(QStringLiteral("saved"), QFileInfo(saved).fileName());
            told.insert(QStringLiteral("saved-bytes"), QFileInfo(saved).size());
            done();
        });
        QObject::connect(&fetcher, &PodnapisiClient::failed, &fetcher, [&told, done](const QString &message) {
            told.insert(QStringLiteral("save-error"), message);
            done();
        });
        fetcher.download(found.constFirst(), path);
    });
    told.insert(QStringLiteral("save-answered"), inTime);
    return told;
}

// One list of the Live TV & Radio dialog, loaded as it loads them.
QJsonObject stations(const QString &key, const QUrl &url, bool tv)
{
    StreamFetcher fetcher;
    QJsonObject told;
    const bool inTime = answered(60, [&](const std::function<void()> &done) {
        QObject::connect(&fetcher, &StreamFetcher::loaded, &fetcher,
                         [&told, tv, done](const QString &, const QByteArray &data, const QDateTime &, bool fromCache) {
                             const QList<StreamCatalog::Station> list = tv ? StreamCatalog::parseM3u(data) : StreamCatalog::parseRadioBrowser(data);
                             told.insert(QStringLiteral("stations"), int(list.size()));
                             told.insert(QStringLiteral("first"), list.isEmpty() ? QString() : list.constFirst().name);
                             told.insert(QStringLiteral("first-url"), list.isEmpty() ? QString() : list.constFirst().url);
                             told.insert(QStringLiteral("from-cache"), fromCache);
                             done();
                         });
        QObject::connect(&fetcher, &StreamFetcher::failed, &fetcher, [&told, done](const QString &, const QString &error) {
            told.insert(QStringLiteral("error"), error);
            done();
        });
        fetcher.fetch(key, url, true);
    });
    told.insert(QStringLiteral("answered"), inTime);
    return told;
}

QJsonObject download(const QString &url, MediaDownloader::Format format, const QString &folder)
{
    MediaDownloader downloader;
    QJsonObject told;
    QStringList stages;
    bool started = false;
    const bool inTime = answered(300, [&](const std::function<void()> &done) {
        QObject::connect(&downloader, &MediaDownloader::stageChanged, &downloader, [&stages](const QString &stage) {
            if (!stages.contains(stage))
                stages.append(stage);
        });
        QObject::connect(&downloader, &MediaDownloader::finished, &downloader,
                         [&told, done](bool ok, const QString &path, const QString &error) {
                             told.insert(QStringLiteral("ok"), ok);
                             told.insert(QStringLiteral("file"), QFileInfo(path).fileName());
                             told.insert(QStringLiteral("bytes"), QFileInfo(path).size());
                             told.insert(QStringLiteral("error"), error);
                             done();
                         });
        started = downloader.start(url, format, folder);
        if (!started)
            done();
    });
    if (!inTime)
        downloader.cancel();
    told.insert(QStringLiteral("started"), started);
    told.insert(QStringLiteral("answered"), inTime);
    told.insert(QStringLiteral("stages"), QJsonArray::fromStringList(stages));
    return told;
}

} // namespace

int main(int argc, char *argv[])
{
    // Settings and caches of its own: the user's are not read or written.
    QTemporaryDir home;
    qputenv("XDG_CONFIG_HOME", (home.path() + QStringLiteral("/config")).toLocal8Bit());
    qputenv("XDG_CACHE_HOME", (home.path() + QStringLiteral("/cache")).toLocal8Bit());

    QApplication app(argc, argv);
    QApplication::setApplicationName(QStringLiteral("top-player"));
    HostTools::useBundledTools();

    QCommandLineParser parser;
    parser.addHelpOption();
    QCommandLineOption downloadTo(QStringLiteral("download"),
                                  QStringLiteral("Also download one short video into this folder, as MP3 and as video."),
                                  QStringLiteral("dir"));
    parser.addOption(downloadTo);
    parser.process(app);

    QJsonObject report;
    QJsonObject tools;
    for (const char *tool : {"yt-dlp", "ffmpeg", "ffprobe", "deno"})
        tools.insert(QString::fromLatin1(tool), QStandardPaths::findExecutable(QString::fromLatin1(tool)));
    report.insert(QStringLiteral("tools"), tools);
    report.insert(QStringLiteral("secure-connections"),
                  QJsonObject{{QStringLiteral("supported"), QSslSocket::supportsSsl()},
                              {QStringLiteral("backend"), QSslSocket::activeBackend()}});

    report.insert(QStringLiteral("youtube-search"), youtubeSearch());
    report.insert(QStringLiteral("spotify-search"), spotifySearch());
    report.insert(QStringLiteral("lyrics"), lyrics());
    const QString folder = parser.value(downloadTo);
    if (!folder.isEmpty())
        QDir().mkpath(folder);
    report.insert(QStringLiteral("subtitles"), subtitles(folder));
    // Ethiopia leads the dialog's list of countries.
    report.insert(QStringLiteral("radio"), stations(QStringLiteral("netcheck-radio"), StreamCatalog::radioCountryUrl(QStringLiteral("et")), false));
    report.insert(QStringLiteral("live-tv"), stations(QStringLiteral("netcheck-tv"), StreamCatalog::tvCountryUrl(QStringLiteral("et")), true));
    if (!folder.isEmpty()) {
        // "Me at the zoo", 19 seconds: the first video on YouTube.
        const QString video = QStringLiteral("https://www.youtube.com/watch?v=jNQXAC9IVRw");
        report.insert(QStringLiteral("download-mp3"), download(video, MediaDownloader::Format::AudioMp3, folder));
        report.insert(QStringLiteral("download-video"), download(video, MediaDownloader::Format::Max720, folder));
    }

    std::puts(QJsonDocument(report).toJson(QJsonDocument::Indented).constData());
    return 0;
}
