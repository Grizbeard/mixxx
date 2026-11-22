#include "controllers/bulk/inmusicscreenencoder.h"

#include <zlib.h>

#include <QSemaphore>
#include <QtEndian>
#include <algorithm>
#include <cstring>
#include <vector>

namespace {

constexpr int kBytesPerPixel = 3;
// Rows of unchanged pixels allowed inside one band before it is split.
constexpr int kRowGap = 16;
// Column bounds are widened to multiples of this many pixels.
constexpr int kColumnAlign = 16;
// Above this many rectangles, or this share of the screen, send a full frame.
constexpr int kMaxRects = 8;
constexpr double kMaxPartialArea = 0.6;

bool isPacked24(const QImage& image) {
    return image.format() == QImage::Format_RGB888 || image.format() == QImage::Format_BGR888;
}

struct Band {
    int top;
    int bottom; // inclusive
    int left;
    int right; // inclusive
};

} // namespace

InMusicScreenEncoder::InMusicScreenEncoder(int compressionLevel)
        : m_level(std::clamp(compressionLevel, 1, 9)) {
    m_pool.setMaxThreadCount(kMaxStripes);
    m_pool.setObjectName(QStringLiteral("InMusicScreenEncoder"));
}

InMusicScreenEncoder::~InMusicScreenEncoder() {
    m_pool.waitForDone();
}

void InMusicScreenEncoder::reset() {
    m_previous = QImage();
}

QList<QRect> InMusicScreenEncoder::splitIntoStripes(const QRect& rect, int maxStripes) {
    const int stripes = std::clamp(rect.height() / kMinStripeRows, 1, std::max(1, maxStripes));
    QList<QRect> result;
    result.reserve(stripes);
    int top = rect.top();
    for (int i = 0; i < stripes; ++i) {
        // Spread the remainder over the first stripes so heights differ by at most one row.
        const int height = rect.height() / stripes + (i < rect.height() % stripes ? 1 : 0);
        result.append(QRect(rect.left(), top, rect.width(), height));
        top += height;
    }
    return result;
}

void InMusicScreenEncoder::setCompressionLevel(int level) {
    m_level = std::clamp(level, 1, 9);
}

QList<QByteArray> InMusicScreenEncoder::encode(
        const QImage& frame, bool forceFull, qint32 flags, bool* pSentFull) {
    if (pSentFull) {
        *pSentFull = false;
    }
    if (frame.isNull() || !isPacked24(frame)) {
        return {};
    }
    const QRect full = frame.rect();
    QList<QRect> rects;
    if (forceFull || m_previous.isNull()) {
        rects = {full};
    } else {
        rects = dirtyRects(m_previous, frame);
    }

    QList<QByteArray> blocks;
    blocks.reserve(rects.size());
    for (const QRect& rect : std::as_const(rects)) {
        QByteArray block = encodeRect(frame, rect, m_level, flags, &m_pool);
        if (!block.isEmpty()) {
            blocks.append(std::move(block));
        }
    }
    if (pSentFull) {
        *pSentFull = rects.size() == 1 && rects.first() == full;
    }
    m_previous = frame;
    return blocks;
}

QList<QRect> InMusicScreenEncoder::dirtyRects(const QImage& previous, const QImage& frame) {
    const QRect full = frame.rect();
    if (previous.isNull() || previous.size() != frame.size() ||
            previous.format() != frame.format() || !isPacked24(frame)) {
        return {full};
    }

    const int width = frame.width();
    const int rowBytes = width * kBytesPerPixel;
    QList<Band> bands;
    for (int y = 0; y < frame.height(); ++y) {
        const uchar* pNew = frame.constScanLine(y);
        const uchar* pOld = previous.constScanLine(y);
        if (std::memcmp(pNew, pOld, rowBytes) == 0) {
            continue;
        }
        int left = 0;
        while (std::memcmp(pNew + left * kBytesPerPixel,
                       pOld + left * kBytesPerPixel,
                       kBytesPerPixel) == 0) {
            ++left;
        }
        int right = width - 1;
        while (std::memcmp(pNew + right * kBytesPerPixel,
                       pOld + right * kBytesPerPixel,
                       kBytesPerPixel) == 0) {
            --right;
        }
        if (!bands.isEmpty() && y - bands.last().bottom <= kRowGap) {
            Band& band = bands.last();
            band.bottom = y;
            band.left = std::min(band.left, left);
            band.right = std::max(band.right, right);
        } else {
            bands.append(Band{y, y, left, right});
        }
    }

    QList<QRect> rects;
    qint64 area = 0;
    for (const Band& band : std::as_const(bands)) {
        const int left = band.left / kColumnAlign * kColumnAlign;
        const int right = std::min(width, (band.right / kColumnAlign + 1) * kColumnAlign);
        const QRect rect(left, band.top, right - left, band.bottom - band.top + 1);
        area += static_cast<qint64>(rect.width()) * rect.height();
        rects.append(rect);
    }
    if (rects.size() > kMaxRects ||
            area > kMaxPartialArea * static_cast<double>(full.width()) * full.height()) {
        return {full};
    }
    return rects;
}

namespace {

struct Slice {
    QByteArray data; // raw deflate data
    uLong adler = 1; // adler32 of the slice's uncompressed bytes
    uLong rawSize = 0;
    bool ok = false;
};

// Raw-deflates rows [rect.top(), rect.bottom()] of `frame`. Every slice but
// the last ends with a sync flush (an empty, byte-aligned stored block that is
// not marked final), so slices compressed independently can be concatenated
// into one valid deflate stream. This is how pigz compresses in parallel.
Slice deflateSlice(const QImage& frame, const QRect& rect, int level, bool last) {
    Slice slice;
    const int rowBytes = rect.width() * kBytesPerPixel;
    slice.rawSize = static_cast<uLong>(rowBytes) * static_cast<uLong>(rect.height());

    z_stream zs{};
    if (deflateInit2(&zs, level, Z_DEFLATED, -MAX_WBITS, 8, Z_DEFAULT_STRATEGY) != Z_OK) {
        return slice;
    }
    // deflateBound covers the stream with Z_FINISH; leave room for a sync flush.
    const uLong bound = deflateBound(&zs, slice.rawSize) + 16;
    slice.data.resize(static_cast<qsizetype>(bound));
    zs.next_out = reinterpret_cast<Bytef*>(slice.data.data());
    zs.avail_out = static_cast<uInt>(bound);
    for (int y = rect.top(); y <= rect.bottom(); ++y) {
        // zlib's API is not const-correct; deflate() does not write to next_in.
        auto* pRow = const_cast<Bytef*>(frame.constScanLine(y) + rect.left() * kBytesPerPixel);
        slice.adler = adler32(slice.adler, pRow, static_cast<uInt>(rowBytes));
        zs.next_in = pRow;
        zs.avail_in = static_cast<uInt>(rowBytes);
        const int flush = y < rect.bottom() ? Z_NO_FLUSH : (last ? Z_FINISH : Z_SYNC_FLUSH);
        const int result = deflate(&zs, flush);
        if (result == Z_STREAM_ERROR || zs.avail_in != 0 ||
                (flush == Z_FINISH && result != Z_STREAM_END)) {
            deflateEnd(&zs);
            return slice;
        }
    }
    slice.data.resize(static_cast<qsizetype>(zs.total_out));
    deflateEnd(&zs);
    slice.ok = true;
    return slice;
}

} // namespace

QByteArray InMusicScreenEncoder::encodeRect(const QImage& frame,
        const QRect& rect,
        int level,
        qint32 flags,
        QThreadPool* pPool) {
    // Tall rectangles are compressed in slices on several threads, but still
    // sent as one block: the device repaints after every block, so a frame
    // split over several blocks can show half old, half new (tearing).
    const QList<QRect> pieces = pPool ? splitIntoStripes(rect, kMaxStripes) : QList<QRect>{rect};
    std::vector<Slice> slices(pieces.size());
    if (pieces.size() == 1) {
        slices[0] = deflateSlice(frame, rect, level, true);
    } else {
        QSemaphore done;
        for (qsizetype i = 0; i < pieces.size(); ++i) {
            const bool last = i == pieces.size() - 1;
            pPool->start([&, i, last]() {
                slices[i] = deflateSlice(frame, pieces.at(i), level, last);
                done.release();
            });
        }
        done.acquire(static_cast<int>(pieces.size()));
    }

    qsizetype compressedSize = 0;
    uLong adler = 1;
    for (const Slice& slice : slices) {
        if (!slice.ok) {
            return {};
        }
        compressedSize += slice.data.size();
        adler = adler32_combine(adler, slice.adler, static_cast<z_off_t>(slice.rawSize));
    }

    // zlib wrapper (RFC 1950): 2-byte header, raw deflate data, adler32 (big-endian).
    QByteArray block(kBlockHeaderSize, Qt::Uninitialized);
    block.reserve(kBlockHeaderSize + 2 + compressedSize + 4);
    // CMF 0x78: deflate, 32 KiB window. FLG: no dictionary, a level hint, and
    // check bits so that (CMF * 256 + FLG) % 31 == 0.
    const int levelHint = level <= 1 ? 0 : (level <= 5 ? 1 : (level == 6 ? 2 : 3));
    int flg = levelHint << 6;
    flg += 31 - ((0x78 * 256 + flg) % 31);
    block.append(static_cast<char>(0x78));
    block.append(static_cast<char>(flg));
    for (const Slice& slice : slices) {
        block.append(slice.data);
    }
    char trailer[4];
    qToBigEndian<quint32>(static_cast<quint32>(adler), trailer);
    block.append(trailer, 4);

    // The length counts everything after itself: service byte, header, data.
    uchar* pOut = reinterpret_cast<uchar*>(block.data());
    qToLittleEndian<quint32>(static_cast<quint32>(block.size() - 4), pOut);
    pOut[4] = kImageService;
    qToLittleEndian<qint32>(flags, pOut + 5);
    qToLittleEndian<qint16>(static_cast<qint16>(rect.x()), pOut + 9);
    qToLittleEndian<qint16>(static_cast<qint16>(rect.y()), pOut + 11);
    qToLittleEndian<quint16>(static_cast<quint16>(rect.width()), pOut + 13);
    qToLittleEndian<quint16>(static_cast<quint16>(rect.height()), pOut + 15);
    return block;
}
