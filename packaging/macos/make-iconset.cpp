// Writes the app's logo as a macOS iconset, the folder of pictures that
// iconutil turns into an .icns: make-iconset <folder>
//
// Run while building (see the APPLE part of CMakeLists.txt), so the icon in
// Finder and the Dock is the logo the player draws itself.

#include "Icons.h"

#include <QDir>
#include <QGuiApplication>
#include <QImage>
#include <QPainter>

int main(int argc, char *argv[])
{
    QGuiApplication app(argc, argv);
    if (argc != 2)
        return 2;
    const QDir dir(QString::fromLocal8Bit(argv[1]));
    if (!dir.mkpath(QStringLiteral(".")))
        return 1;
    // The system's icons leave a margin around their tile, which is 824 of
    // 1024 across; the logo's tile is 223 of its 256.
    const double scale = (824.0 / 1024.0) / (223.0 / 256.0);
    for (int points : {16, 32, 128, 256, 512}) {
        for (int factor : {1, 2}) {
            const int pixels = points * factor;
            QImage image(pixels, pixels, QImage::Format_ARGB32_Premultiplied);
            image.fill(Qt::transparent);
            const int logo = qRound(pixels * scale);
            QPainter painter(&image);
            painter.drawPixmap((pixels - logo) / 2, (pixels - logo) / 2, appLogo(logo, 1.0));
            painter.end();
            const QString name = factor == 1 ? QStringLiteral("icon_%1x%1.png") : QStringLiteral("icon_%1x%1@2x.png");
            if (!image.save(dir.filePath(name.arg(points))))
                return 1;
        }
    }
    return 0;
}
