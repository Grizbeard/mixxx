#pragma once

#include <QByteArray>
#include <QImage>
#include <QList>
#include <QRect>
#include <QThreadPool>

/// Encodes rendered frames for the inMusic "remote screen" USB protocol, used
/// by the Denon DJ PRIME 4 main touchscreen in Computer Mode.
///
/// Each changed rectangle becomes one image-stream block:
///   u32 LE length (service byte + header + data), u8 service 2,
///   i32 LE flags, i16 LE x, i16 LE y, u16 LE w, u16 LE h,
///   zlib stream of h rows of w pixels, 3 bytes per pixel.
/// With flags 0 the device expects B,G,R bytes; flags 0x2 makes it swap to R,G,B.
///
/// The encoder keeps the last frame it encoded and only sends what changed.
/// Tall rectangles are compressed in horizontal slices on several threads and
/// joined into one zlib stream. It must be told the previous frame is unknown
/// (reset()) whenever the device may have lost its canvas, so that the next
/// frame goes out in full.
class InMusicScreenEncoder {
  public:
    static constexpr quint8 kImageService = 2;
    static constexpr int kBlockHeaderSize = 4 + 1 + 12;
    /// At most this many slices (and compression threads) per rectangle.
    static constexpr int kMaxStripes = 4;
    /// Rectangles are only sliced into pieces at least this tall.
    static constexpr int kMinStripeRows = 100;

    explicit InMusicScreenEncoder(int compressionLevel = 1);
    ~InMusicScreenEncoder();

    /// Encode `frame` (Format_RGB888 or Format_BGR888, 3 bytes per pixel) as a
    /// list of blocks ready to send. Returns no blocks if nothing changed.
    /// `pSentFull` is set to whether the result is one full frame.
    QList<QByteArray> encode(const QImage& frame,
            bool forceFull,
            qint32 flags = 0,
            bool* pSentFull = nullptr);

    /// Forget the previous frame; the next encode() sends a full frame.
    void reset();

    void setCompressionLevel(int level);

    /// The rectangles that differ between `previous` and `frame`, merged into
    /// row bands. Returns one full-frame rectangle when the change is large or
    /// fragmented, or when the frames cannot be compared.
    static QList<QRect> dirtyRects(const QImage& previous, const QImage& frame);

    /// `rect` cut into up to `maxStripes` full-width stripes of at least
    /// kMinStripeRows rows each (or `rect` itself if it is too short).
    static QList<QRect> splitIntoStripes(const QRect& rect, int maxStripes);

    /// One image-stream block for `rect` of `frame`. With a thread pool, tall
    /// rectangles are compressed in parallel slices. Thread-safe.
    static QByteArray encodeRect(const QImage& frame,
            const QRect& rect,
            int level,
            qint32 flags,
            QThreadPool* pPool = nullptr);

  private:
    QImage m_previous;
    int m_level;
    QThreadPool m_pool;
};
