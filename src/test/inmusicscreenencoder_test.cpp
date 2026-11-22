#include <gtest/gtest.h>

#include <QImage>
#include <QThreadPool>
#include <QtEndian>
#include <cstring>

#include "controllers/bulk/inmusicscreenencoder.h"

namespace {

// 70 px * 3 bytes = 210 bytes per row, which QImage pads to 212: the encoder
// must not send the padding.
constexpr int kWidth = 70;
constexpr int kHeight = 40;

QImage makeFrame() {
    QImage image(kWidth, kHeight, QImage::Format_RGB888);
    for (int y = 0; y < kHeight; ++y) {
        uchar* pRow = image.scanLine(y);
        for (int x = 0; x < kWidth * 3; ++x) {
            pRow[x] = static_cast<uchar>((x * 7 + y * 13) & 0xff);
        }
    }
    return image;
}

void paint(QImage* pImage, const QRect& rect, uchar value) {
    for (int y = rect.top(); y <= rect.bottom(); ++y) {
        std::memset(pImage->scanLine(y) + rect.left() * 3, value, rect.width() * 3);
    }
}

struct Block {
    quint32 length;
    quint8 service;
    qint32 flags;
    QRect rect;
    QByteArray pixels;
};

Block parse(const QByteArray& data) {
    Block block{};
    EXPECT_GE(data.size(), InMusicScreenEncoder::kBlockHeaderSize);
    const char* p = data.constData();
    block.length = qFromLittleEndian<quint32>(p);
    block.service = static_cast<quint8>(p[4]);
    block.flags = qFromLittleEndian<qint32>(p + 5);
    block.rect = QRect(qFromLittleEndian<qint16>(p + 9),
            qFromLittleEndian<qint16>(p + 11),
            qFromLittleEndian<quint16>(p + 13),
            qFromLittleEndian<quint16>(p + 15));
    // qUncompress wants the uncompressed size as a big-endian u32 in front of
    // the zlib stream.
    QByteArray zlib(4, Qt::Uninitialized);
    qToBigEndian<quint32>(block.rect.width() * block.rect.height() * 3, zlib.data());
    zlib.append(data.mid(InMusicScreenEncoder::kBlockHeaderSize));
    block.pixels = qUncompress(zlib);
    return block;
}

QByteArray pixelsOf(const QImage& image, const QRect& rect) {
    QByteArray out;
    for (int y = rect.top(); y <= rect.bottom(); ++y) {
        out.append(reinterpret_cast<const char*>(image.constScanLine(y) + rect.left() * 3),
                rect.width() * 3);
    }
    return out;
}

} // namespace

TEST(InMusicScreenEncoderTest, FirstFrameIsFullAndRoundTrips) {
    InMusicScreenEncoder encoder(1);
    const QImage frame = makeFrame();
    bool full = false;
    const QList<QByteArray> blocks = encoder.encode(frame, false, 0, &full);
    ASSERT_EQ(1, blocks.size());
    EXPECT_TRUE(full);

    const Block block = parse(blocks.first());
    EXPECT_EQ(static_cast<quint32>(blocks.first().size() - 4), block.length);
    EXPECT_EQ(2, block.service);
    EXPECT_EQ(0, block.flags);
    EXPECT_EQ(frame.rect(), block.rect);
    EXPECT_EQ(pixelsOf(frame, frame.rect()), block.pixels);
}

TEST(InMusicScreenEncoderTest, FlagsAreWritten) {
    InMusicScreenEncoder encoder(3);
    const QList<QByteArray> blocks = encoder.encode(makeFrame(), true, 0x2);
    ASSERT_EQ(1, blocks.size());
    EXPECT_EQ(0x2, parse(blocks.first()).flags);
}

TEST(InMusicScreenEncoderTest, UnchangedFrameSendsNothing) {
    InMusicScreenEncoder encoder;
    const QImage frame = makeFrame();
    encoder.encode(frame, false);
    EXPECT_TRUE(encoder.encode(frame, false).isEmpty());
}

TEST(InMusicScreenEncoderTest, SmallChangeSendsAlignedRectangle) {
    InMusicScreenEncoder encoder;
    QImage frame = makeFrame();
    encoder.encode(frame, false);

    frame = frame.copy();
    paint(&frame, QRect(20, 10, 5, 3), 0xee);
    bool full = true;
    const QList<QByteArray> blocks = encoder.encode(frame, false, 0, &full);
    ASSERT_EQ(1, blocks.size());
    EXPECT_FALSE(full);

    const Block block = parse(blocks.first());
    // Columns widen to multiples of 16 px; rows stay exact.
    EXPECT_EQ(QRect(16, 10, 16, 3), block.rect);
    EXPECT_EQ(pixelsOf(frame, block.rect), block.pixels);
}

TEST(InMusicScreenEncoderTest, RightEdgeIsClampedToTheFrame) {
    QImage previous = makeFrame();
    QImage frame = previous.copy();
    paint(&frame, QRect(kWidth - 2, 0, 2, 1), 0x01);
    const QList<QRect> rects = InMusicScreenEncoder::dirtyRects(previous, frame);
    ASSERT_EQ(1, rects.size());
    EXPECT_EQ(QRect(64, 0, kWidth - 64, 1), rects.first());
}

TEST(InMusicScreenEncoderTest, DistantChangesBecomeSeparateBands) {
    QImage previous = makeFrame();
    QImage frame = previous.copy();
    paint(&frame, QRect(0, 0, 4, 1), 0x01);
    paint(&frame, QRect(0, 30, 4, 1), 0x02);
    const QList<QRect> rects = InMusicScreenEncoder::dirtyRects(previous, frame);
    ASSERT_EQ(2, rects.size());
    EXPECT_EQ(QRect(0, 0, 16, 1), rects.at(0));
    EXPECT_EQ(QRect(0, 30, 16, 1), rects.at(1));
}

TEST(InMusicScreenEncoderTest, NearbyChangesMerge) {
    QImage previous = makeFrame();
    QImage frame = previous.copy();
    paint(&frame, QRect(0, 0, 4, 1), 0x01);
    paint(&frame, QRect(40, 10, 4, 1), 0x02);
    const QList<QRect> rects = InMusicScreenEncoder::dirtyRects(previous, frame);
    ASSERT_EQ(1, rects.size());
    EXPECT_EQ(QRect(0, 0, 48, 11), rects.first());
}

TEST(InMusicScreenEncoderTest, LargeChangeSendsFullFrame) {
    InMusicScreenEncoder encoder;
    QImage frame = makeFrame();
    encoder.encode(frame, false);
    frame = frame.copy();
    paint(&frame, QRect(0, 0, kWidth, kHeight * 3 / 4), 0x55);
    bool full = false;
    const QList<QByteArray> blocks = encoder.encode(frame, false, 0, &full);
    ASSERT_EQ(1, blocks.size());
    EXPECT_TRUE(full);
    EXPECT_EQ(frame.rect(), parse(blocks.first()).rect);
}

TEST(InMusicScreenEncoderTest, ResetForcesFullFrame) {
    InMusicScreenEncoder encoder;
    const QImage frame = makeFrame();
    encoder.encode(frame, false);
    encoder.reset();
    bool full = false;
    EXPECT_EQ(1, encoder.encode(frame, false, 0, &full).size());
    EXPECT_TRUE(full);
}

TEST(InMusicScreenEncoderTest, RejectsOtherPixelFormats) {
    InMusicScreenEncoder encoder;
    QImage rgba(8, 8, QImage::Format_RGBA8888);
    rgba.fill(Qt::red);
    EXPECT_TRUE(encoder.encode(rgba, true).isEmpty());
}

TEST(InMusicScreenEncoderTest, SplitsTallRectanglesIntoEvenStripes) {
    const QList<QRect> four = InMusicScreenEncoder::splitIntoStripes(QRect(0, 0, 1280, 800), 4);
    ASSERT_EQ(4, four.size());
    for (int i = 0; i < 4; ++i) {
        EXPECT_EQ(QRect(0, i * 200, 1280, 200), four.at(i));
    }
    const QList<QRect> two = InMusicScreenEncoder::splitIntoStripes(QRect(16, 101, 64, 251), 4);
    ASSERT_EQ(2, two.size());
    EXPECT_EQ(QRect(16, 101, 64, 126), two.at(0));
    EXPECT_EQ(QRect(16, 227, 64, 125), two.at(1));
    EXPECT_EQ(1, InMusicScreenEncoder::splitIntoStripes(QRect(0, 0, 1280, 199), 4).size());
}

TEST(InMusicScreenEncoderTest, FullFramesAreOneBlockCompressedInParallel) {
    QImage frame(1280, 800, QImage::Format_RGB888);
    for (int y = 0; y < frame.height(); ++y) {
        uchar* pRow = frame.scanLine(y);
        for (int x = 0; x < frame.width() * 3; ++x) {
            pRow[x] = static_cast<uchar>((x + y * 3) & 0xff);
        }
    }
    InMusicScreenEncoder encoder(1);
    bool full = false;
    // Four slices are compressed on separate threads and joined into one zlib
    // stream: one block, so the device repaints once (no tearing).
    // qUncompress checks the combined adler32.
    for (int i = 0; i < 2; ++i) {
        const QList<QByteArray> blocks = encoder.encode(frame, true, 0, &full);
        ASSERT_EQ(1, blocks.size());
        EXPECT_TRUE(full);
        const Block block = parse(blocks.first());
        EXPECT_EQ(frame.rect(), block.rect);
        EXPECT_EQ(pixelsOf(frame, frame.rect()), block.pixels);
        EXPECT_EQ(0x78, static_cast<uchar>(blocks.first().at(InMusicScreenEncoder::kBlockHeaderSize)));
        EXPECT_EQ(0, (0x78 * 256 + static_cast<uchar>(blocks.first().at(InMusicScreenEncoder::kBlockHeaderSize + 1))) % 31);
    }
}

TEST(InMusicScreenEncoderTest, ParallelAndSerialEncodingDecodeAlike) {
    QImage frame(300, 450, QImage::Format_RGB888);
    for (int y = 0; y < frame.height(); ++y) {
        uchar* pRow = frame.scanLine(y);
        for (int x = 0; x < frame.width() * 3; ++x) {
            pRow[x] = static_cast<uchar>((x * y) & 0xff);
        }
    }
    QThreadPool pool;
    const QRect rect(10, 20, 250, 401);
    for (int level : {1, 3, 9}) {
        const Block serial = parse(InMusicScreenEncoder::encodeRect(frame, rect, level, 0));
        const Block parallel = parse(InMusicScreenEncoder::encodeRect(frame, rect, level, 0, &pool));
        EXPECT_EQ(pixelsOf(frame, rect), serial.pixels);
        EXPECT_EQ(pixelsOf(frame, rect), parallel.pixels);
        EXPECT_EQ(rect, parallel.rect);
    }
}
