#include "controllers/bulk/inmusicscreenencoder.h"

#include <zlib.h>

#include <QtEndian>
#include <algorithm>
#include <cstring>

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
}

void InMusicScreenEncoder::reset() {
    m_previous = QImage();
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
        blocks.append(encodeRect(frame, rect, m_level, flags));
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

QByteArray InMusicScreenEncoder::encodeRect(
        const QImage& frame, const QRect& rect, int level, qint32 flags) {
    const int rowBytes = rect.width() * kBytesPerPixel;
    const uLong rawSize = static_cast<uLong>(rowBytes) * static_cast<uLong>(rect.height());

    z_stream zs{};
    if (deflateInit(&zs, level) != Z_OK) {
        return {};
    }
    const uLong bound = deflateBound(&zs, rawSize);
    QByteArray block(kBlockHeaderSize + static_cast<qsizetype>(bound), Qt::Uninitialized);

    uchar* pOut = reinterpret_cast<uchar*>(block.data());
    zs.next_out = pOut + kBlockHeaderSize;
    zs.avail_out = static_cast<uInt>(bound);
    for (int y = rect.top(); y <= rect.bottom(); ++y) {
        // zlib's API is not const-correct; deflate() does not write to next_in.
        zs.next_in = const_cast<Bytef*>(frame.constScanLine(y) + rect.left() * kBytesPerPixel);
        zs.avail_in = static_cast<uInt>(rowBytes);
        const int flush = y == rect.bottom() ? Z_FINISH : Z_NO_FLUSH;
        const int result = deflate(&zs, flush);
        if (result == Z_STREAM_ERROR || (flush == Z_FINISH && result != Z_STREAM_END)) {
            deflateEnd(&zs);
            return {};
        }
    }
    const auto compressedSize = static_cast<qsizetype>(zs.total_out);
    deflateEnd(&zs);
    block.resize(kBlockHeaderSize + compressedSize);

    // The length counts everything after itself: service byte, header, data.
    qToLittleEndian<quint32>(static_cast<quint32>(block.size() - 4), pOut);
    pOut[4] = kImageService;
    qToLittleEndian<qint32>(flags, pOut + 5);
    qToLittleEndian<qint16>(static_cast<qint16>(rect.x()), pOut + 9);
    qToLittleEndian<qint16>(static_cast<qint16>(rect.y()), pOut + 11);
    qToLittleEndian<quint16>(static_cast<quint16>(rect.width()), pOut + 13);
    qToLittleEndian<quint16>(static_cast<quint16>(rect.height()), pOut + 15);
    return block;
}
