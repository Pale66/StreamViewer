#include "app/log_reader.h"

#include <QFile>
#include <QTemporaryDir>
#include <QTest>

class LogReaderTest : public QObject
{
    Q_OBJECT

private slots:
    void readsWholeSmallFile();
    void keepsOnlyTheTailLines();
    void startsByteWindowOnALineBoundary();
    void normalizesCrlfAndTrailingNewline();
    void missingFileIsEmpty();
    void listsRotatedFilesInOrder();
    void namesCurrentAndRotatedFiles();

private:
    static QString writeLog(const QTemporaryDir& dir, const QString& name, const QByteArray& contents);
};

QString LogReaderTest::writeLog(const QTemporaryDir& dir, const QString& name, const QByteArray& contents)
{
    const QString path = dir.filePath(name);
    QFile file(path);
    if (!file.open(QIODevice::WriteOnly)) {
        return QString();
    }
    file.write(contents);
    file.close();
    return path;
}

void LogReaderTest::readsWholeSmallFile()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString path = writeLog(dir, QStringLiteral("streamviewer.log"),
                                  QByteArrayLiteral("first\nsecond\nthird\n"));

    const LogReader::Tail tail = LogReader::readTail(path, 100);
    QVERIFY(tail.exists);
    QVERIFY(!tail.truncated);
    QCOMPARE(tail.text, QStringLiteral("first\nsecond\nthird\n"));
    QCOMPARE(tail.fileSize, 19);
}

void LogReaderTest::keepsOnlyTheTailLines()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    QByteArray contents;
    for (int index = 0; index < 10; ++index) {
        contents += QStringLiteral("line %1\n").arg(index).toUtf8();
    }
    const QString path = writeLog(dir, QStringLiteral("streamviewer.log"), contents);

    const LogReader::Tail tail = LogReader::readTail(path, 3);
    QVERIFY(tail.exists);
    QVERIFY(tail.truncated);
    QCOMPARE(tail.text, QStringLiteral("line 7\nline 8\nline 9\n"));
}

void LogReaderTest::startsByteWindowOnALineBoundary()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    QByteArray contents;
    for (int index = 0; index < 50; ++index) {
        contents += QByteArrayLiteral("aaaaaaaaaa\n");
    }
    const QString path = writeLog(dir, QStringLiteral("streamviewer.log"), contents);

    const LogReader::Tail tail = LogReader::readTail(path, 100, 25);
    QVERIFY(tail.exists);
    QVERIFY(tail.truncated);

    const QStringList lines = tail.text.split(QLatin1Char('\n'), Qt::SkipEmptyParts);
    QVERIFY(!lines.isEmpty());
    for (const QString& line : lines) {
        QCOMPARE(line, QStringLiteral("aaaaaaaaaa"));
    }
}

void LogReaderTest::normalizesCrlfAndTrailingNewline()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString path = writeLog(dir, QStringLiteral("streamviewer.log"),
                                  QByteArrayLiteral("first\r\nsecond\r\n"));

    const LogReader::Tail tail = LogReader::readTail(path);
    QCOMPARE(tail.text, QStringLiteral("first\nsecond\n"));
}

void LogReaderTest::missingFileIsEmpty()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());

    const LogReader::Tail tail = LogReader::readTail(dir.filePath(QStringLiteral("absent.log")));
    QVERIFY(!tail.exists);
    QVERIFY(!tail.truncated);
    QVERIFY(tail.text.isEmpty());
    QCOMPARE(tail.fileSize, 0);
}

void LogReaderTest::listsRotatedFilesInOrder()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString current = writeLog(dir, QStringLiteral("streamviewer.log"), QByteArrayLiteral("a\n"));
    QVERIFY(!current.isEmpty());
    QVERIFY(!writeLog(dir, QStringLiteral("streamviewer.log.1"), QByteArrayLiteral("b\n")).isEmpty());
    QVERIFY(!writeLog(dir, QStringLiteral("streamviewer.log.2"), QByteArrayLiteral("c\n")).isEmpty());

    const QStringList files = LogReader::files(current);
    QCOMPARE(files.size(), 3);
    QCOMPARE(files.at(0), current);
    QCOMPARE(files.at(1), current + QStringLiteral(".1"));
    QCOMPARE(files.at(2), current + QStringLiteral(".2"));
}

void LogReaderTest::namesCurrentAndRotatedFiles()
{
    const QString current = QStringLiteral("C:/logs/streamviewer.log");
    QCOMPARE(LogReader::displayName(current, current), QStringLiteral("Current log"));
    QCOMPARE(LogReader::displayName(current + QStringLiteral(".1"), current),
             QStringLiteral("Previous log 1"));
    QCOMPARE(LogReader::displayName(current + QStringLiteral(".3"), current),
             QStringLiteral("Previous log 3"));
}

QTEST_GUILESS_MAIN(LogReaderTest)

#include "test_log_reader.moc"
