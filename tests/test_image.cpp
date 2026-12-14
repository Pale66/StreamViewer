#include "webp_fixture.h"

#include <QImage>
#include <QImageReader>
#include <QSize>
#include <QTest>

class ImageTest : public QObject
{
    Q_OBJECT

private slots:
    void webpPluginIsDeployed();
    void decodesWebpAvatar();
};

void ImageTest::webpPluginIsDeployed()
{
    const QList<QByteArray> formats = QImageReader::supportedImageFormats();
    QVERIFY2(formats.contains(QByteArrayLiteral("webp")),
             "The Qt WebP image plugin is not deployed, so platform avatars cannot be decoded.");
}

void ImageTest::decodesWebpAvatar()
{
    QImage image;
    QVERIFY2(image.loadFromData(webpFixture()), "The WebP fixture could not be decoded.");
    QCOMPARE(image.size(), QSize(8, 8));
}

QTEST_GUILESS_MAIN(ImageTest)

#include "test_image.moc"
