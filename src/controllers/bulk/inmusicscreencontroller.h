#pragma once

#include <QElapsedTimer>
#include <QHash>
#include <QImage>
#include <QList>
#include <QMutex>
#include <QPointF>
#include <QSize>
#include <QThread>
#include <QWaitCondition>
#include <atomic>
#include <memory>

#include "controllers/bulk/inmusicscreenencoder.h"
#include "controllers/bulk/inmusicscreensupported.h"
#include "controllers/controller.h"
#include "controllers/hid/legacyhidcontrollermapping.h"

struct libusb_context;
struct libusb_device_handle;
struct libusb_device_descriptor;
class QTimer;

/// Reads one IN endpoint of an inMusic remote screen and splits the stream
/// into blocks (u32 LE length + payload). Emits each non-empty payload.
class InMusicScreenReader : public QThread {
    Q_OBJECT
  public:
    InMusicScreenReader(libusb_device_handle* pHandle,
            unsigned char endpoint,
            int readSize,
            bool interrupt);

    void stop() {
        m_stop.store(true);
    }

  signals:
    /// Service byte followed by the service payload.
    void blockReceived(const QByteArray& payload);
    void failed(const QString& error);

  protected:
    void run() override;

  private:
    libusb_device_handle* const m_pHandle;
    const unsigned char m_endpoint;
    const int m_readSize;
    const bool m_interrupt;
    std::atomic<bool> m_stop;
};

/// Owns every OUT transfer to an inMusic remote screen, so blocks never
/// interleave. Control blocks (SMEX, PingPong) go first; then the newest
/// rendered frame, encoded against the last frame actually sent.
class InMusicScreenWriter : public QThread {
    Q_OBJECT
  public:
    InMusicScreenWriter(libusb_device_handle* pHandle, unsigned char endpoint);

    /// Thread-safe. A complete block, sent as one transfer.
    void enqueueControl(const QByteArray& block);
    /// Thread-safe. Replaces any frame not yet sent.
    void submitFrame(const QImage& frame, qint32 flags);
    /// Thread-safe. While disabled, frames are kept but not sent. Enabling
    /// forgets the device's canvas: the next frames go out in full.
    void setFramesEnabled(bool enabled);
    /// Thread-safe. Sends what is queued, then ends the thread.
    void stop();

  signals:
    void failed(const QString& error);

  protected:
    void run() override;

  private:
    bool write(const QByteArray& block);
    void sendFrame(const QImage& frame, qint32 flags);
    void logStats();

    libusb_device_handle* const m_pHandle;
    const unsigned char m_endpoint;

    QMutex m_mutex;
    QWaitCondition m_wake;
    QList<QByteArray> m_control;
    QImage m_frame;
    qint32 m_frameFlags;
    bool m_hasFrame;
    bool m_framesEnabled;
    bool m_resetCanvas;
    bool m_stop;
    int m_framesReplaced;

    // Writer thread only.
    bool m_failed;
    InMusicScreenEncoder m_encoder;
    QElapsedTimer m_sinceEnabled;
    QElapsedTimer m_sinceFull;
    QElapsedTimer m_sinceStats;
    QElapsedTimer m_sinceDump;
    int m_statFrames;
    int m_statFullFrames;
    int m_statBlocks;
    qint64 m_statBytes;
    qint64 m_statEncodeNs;
    qint64 m_statWriteNs;
    qint64 m_statWriteMaxNs;
};

/// The main touchscreen of an inMusic device in Computer Mode (Denon DJ
/// PRIME 4: 15e4:a008). Speaks the remote-screen protocol: PingPong
/// keep-alive, SMEX control, zlib BGR frames, touch events. Frames come from
/// the mapping's QML screen through sendScreenImage(), not from JS.
class InMusicScreenController : public Controller {
    Q_OBJECT
  public:
    InMusicScreenController(libusb_context* pContext,
            libusb_device_handle* pHandle,
            const libusb_device_descriptor* pDescriptor,
            const InMusicScreenDevice& device);
    ~InMusicScreenController() override;

    QString mappingExtension() override;

    void setMapping(std::shared_ptr<LegacyControllerMapping> pMapping) override;

    QList<LegacyControllerMapping::ScriptFileInfo> getMappingScriptFiles() override;
    QList<std::shared_ptr<AbstractLegacyControllerSetting>> getMappingSettings() override;
#ifdef MIXXX_USE_QML
    QList<LegacyControllerMapping::QMLModuleInfo> getMappingModules() override;
    QList<LegacyControllerMapping::ScreenInfo> getMappingInfoScreens() override;

    bool acceptsScreenImages() const override {
        return true;
    }
    void sendScreenImage(const LegacyControllerMapping::ScreenInfo& screen,
            const QImage& frame) override;
#endif

    PhysicalTransportProtocol getPhysicalTransportProtocol() const override {
        return PhysicalTransportProtocol::USB;
    }
    DataRepresentationProtocol getDataRepresentationProtocol() const override {
        return DataRepresentationProtocol::USB_BULK_TRANSFER;
    }

    QString getVendorString() const override {
        return m_manufacturer;
    }
    QString getProductString() const override {
        return m_product;
    }
    std::optional<uint16_t> getVendorId() const override {
        return m_device.vendorId;
    }
    std::optional<uint16_t> getProductId() const override {
        return m_device.productId;
    }
    QString getSerialNumber() const override {
        return m_serial;
    }
    std::optional<uint8_t> getUsbInterfaceNumber() const override {
        return m_device.interfaceNumber;
    }

    bool isMappable() const override {
        return false;
    }

    bool matchMapping(const MappingInfo& mapping) override;

    /// Sends a raw block (u32 LE length + service + payload), e.g. SMEX from
    /// a mapping script.
    bool sendBytes(const QByteArray& data) override;

  protected:
    void send(const QList<int>& data, unsigned int length) override;

  private slots:
    void slotBlockReceived(const QByteArray& payload);
    void slotKeepAlive();
    void slotTransportFailed(const QString& error);

  private:
    int open(const QString& resourcePath) override;
    int close() override;

    void sendHello();
    void sendSmex(const QString& type, const QString& value);
    void handlePingPong(const QByteArray& body);
    void handleSmex(const QByteArray& body);
    void handleTouch(const QByteArray& body);
    /// Turns the first finger's down/move/up into mouse press/move/release
    /// events delivered to the screen's QML scene.
    void deliverTouchAsMouse(qint32 finger, bool down, bool wasDown, QPointF devicePos);
    void stopTransport();

    libusb_context* const m_pContext;
    libusb_device_handle* m_pHandle;
    const InMusicScreenDevice m_device;
    QString m_manufacturer;
    QString m_product;
    QString m_serial;

    std::unique_ptr<LegacyHidControllerMapping> m_pMapping;

    InMusicScreenReader* m_pBulkReader;
    InMusicScreenReader* m_pInterruptReader;
    InMusicScreenWriter* m_pWriter;
    QTimer* m_pKeepAliveTimer;

    bool m_helloAcked;
    bool m_transportFailed;
    int m_settleGeneration;
    QElapsedTimer m_sinceHello;
    QElapsedTimer m_sincePong;
    QHash<qint32, bool> m_fingerDown;
    static constexpr qint32 kNoFinger = -1;
    qint32 m_mouseFinger = kNoFinger; // the finger acting as the mouse

    // Ping round-trip times. The device never acknowledges frames, so a
    // growing round trip is the sign that it is behind on decoding them.
    QElapsedTimer m_clock;
    QList<qint64> m_pingSentAtMs; // pings awaiting a reply, oldest first
    QElapsedTimer m_sinceRttStats;
    int m_rttCount;
    qint64 m_rttSumMs;
    qint64 m_rttMinMs;
    qint64 m_rttMaxMs;
    void logRttStats();
#ifdef MIXXX_USE_QML
    std::atomic<bool> m_warnedExtraScreen;
    QString m_screenIdentifier; // the one screen we drive; set in setMapping()
    QSize m_screenSize;         // that screen's scene size, for scaling touch
#endif
};
