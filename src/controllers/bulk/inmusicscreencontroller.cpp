#include "controllers/bulk/inmusicscreencontroller.h"

#include <libusb.h>

#include <QDateTime>
#include <QMouseEvent>
#include <QTimer>
#include <QtEndian>
#include <algorithm>
#include <cstring>
#include <thread>
#include <utility>

#include "controllers/defs_controllers.h"
#include "controllers/scripting/legacy/controllerscriptenginelegacy.h"
#include "moc_inmusicscreencontroller.cpp"
#include "util/cmdlineargs.h"
#include "util/logger.h"

namespace {

const mixxx::Logger kLogger("InMusicScreen");

constexpr quint8 kServiceSmex = 0;
constexpr quint8 kServicePingPong = 1;
constexpr quint8 kServiceTouch = 3;

constexpr quint8 kPingHello = 0;
constexpr quint8 kPingPing = 1;
constexpr quint8 kPingGoodbye = 2;
constexpr quint8 kPongHello = 3;
constexpr quint8 kPongPing = 4;
constexpr quint8 kPongDeviceGoodbye = 5;

// Any 32-bit id; the device echoes it. "MIXX".
constexpr quint32 kSessionId = 0x4D495858;

// The device drops the link after 4 s without a ping.
constexpr int kKeepAliveMs = 1000;
constexpr int kHelloRetryMs = 2000;
constexpr int kPongTimeoutMs = 3000;
// A full frame sent right after the hello reply is silently dropped: the
// device enables its decoder later, on its UI thread. Wait before sending.
constexpr int kSettleMs = 1000;
// The device never acknowledges frames, so keep re-sending full frames: often
// just after (re)connecting, then occasionally as insurance.
constexpr int kFullFrameBurstMs = 3000;
constexpr int kFullFrameBurstIntervalMs = 500;
constexpr int kFullFrameIntervalMs = 5000;

constexpr int kReadTimeoutMs = 200;
constexpr int kWriteTimeoutMs = 3000;
constexpr quint32 kMaxBlockSize = 4 * 1024 * 1024;
constexpr int kStatsIntervalMs = 10000;
constexpr int kDumpIntervalMs = 3000;

constexpr int kJuceLeftButton = 0x10;

QByteArray makeBlock(quint8 service, const QByteArray& payload) {
    QByteArray block(5, Qt::Uninitialized);
    qToLittleEndian<quint32>(static_cast<quint32>(payload.size() + 1), block.data());
    block[4] = static_cast<char>(service);
    block.append(payload);
    return block;
}

QByteArray pingBlock(quint8 type) {
    QByteArray payload(5, Qt::Uninitialized);
    qToLittleEndian<quint32>(kSessionId, payload.data());
    payload[4] = static_cast<char>(type);
    return makeBlock(kServicePingPong, payload);
}

void appendString(QByteArray* pOut, const QByteArray& utf8) {
    char length[4];
    qToLittleEndian<quint32>(static_cast<quint32>(utf8.size()), length);
    pOut->append(length, 4);
    pOut->append(utf8);
}

QString readString(const QByteArray& data, qsizetype* pOffset) {
    if (*pOffset + 4 > data.size()) {
        return {};
    }
    const quint32 length = qFromLittleEndian<quint32>(data.constData() + *pOffset);
    *pOffset += 4;
    if (static_cast<qsizetype>(length) > data.size() - *pOffset) {
        *pOffset = data.size();
        return {};
    }
    QString result = QString::fromUtf8(data.constData() + *pOffset, length);
    *pOffset += length;
    return result;
}

QString usbString(libusb_device_handle* pHandle, uint8_t index) {
    unsigned char buffer[128] = {0};
    if (index) {
        libusb_get_string_descriptor_ascii(pHandle, index, buffer, sizeof(buffer));
    }
    return QString::fromLatin1(reinterpret_cast<char*>(buffer));
}

float readFloatLE(const char* p) {
    const quint32 bits = qFromLittleEndian<quint32>(p);
    float value;
    std::memcpy(&value, &bits, sizeof(value));
    return value;
}

} // namespace

// ---------------------------------------------------------------------------
// InMusicScreenReader

InMusicScreenReader::InMusicScreenReader(libusb_device_handle* pHandle,
        unsigned char endpoint,
        int readSize,
        bool interrupt)
        : m_pHandle(pHandle),
          m_endpoint(endpoint),
          m_readSize(readSize),
          m_interrupt(interrupt),
          m_stop(false) {
}

void InMusicScreenReader::run() {
    QByteArray buffer;
    QByteArray chunk(m_readSize, Qt::Uninitialized);
    while (!m_stop.load()) {
        int transferred = 0;
        auto* pData = reinterpret_cast<unsigned char*>(chunk.data());
        const int result = m_interrupt
                ? libusb_interrupt_transfer(m_pHandle,
                          m_endpoint,
                          pData,
                          m_readSize,
                          &transferred,
                          kReadTimeoutMs)
                : libusb_bulk_transfer(m_pHandle,
                          m_endpoint,
                          pData,
                          m_readSize,
                          &transferred,
                          kReadTimeoutMs);
        if (result < 0 && result != LIBUSB_ERROR_TIMEOUT) {
            if (!m_stop.load()) {
                emit failed(QStringLiteral("read on endpoint 0x%1: %2")
                                .arg(m_endpoint, 2, 16, QLatin1Char('0'))
                                .arg(QString::fromLatin1(libusb_error_name(result))));
            }
            return;
        }
        if (transferred <= 0) {
            continue;
        }
        buffer.append(chunk.constData(), transferred);
        while (buffer.size() >= 4) {
            const quint32 length = qFromLittleEndian<quint32>(buffer.constData());
            if (length > kMaxBlockSize) {
                kLogger.warning() << "Endpoint" << Qt::hex << m_endpoint
                                  << "sent an impossible block length" << Qt::dec
                                  << length << "- discarding" << buffer.size() << "bytes";
                buffer.clear();
                break;
            }
            if (static_cast<quint64>(buffer.size()) < 4 + static_cast<quint64>(length)) {
                break;
            }
            if (length > 0) {
                emit blockReceived(buffer.mid(4, length));
            }
            buffer.remove(0, 4 + length);
        }
    }
}

// ---------------------------------------------------------------------------
// InMusicScreenWriter

InMusicScreenWriter::InMusicScreenWriter(libusb_device_handle* pHandle, unsigned char endpoint)
        : m_pHandle(pHandle),
          m_endpoint(endpoint),
          m_frameFlags(0),
          m_hasFrame(false),
          m_framesEnabled(false),
          m_resetCanvas(true),
          m_stop(false),
          m_framesReplaced(0),
          m_failed(false),
          m_encoder(1),
          m_statFrames(0),
          m_statFullFrames(0),
          m_statBlocks(0),
          m_statBytes(0),
          m_statEncodeNs(0),
          m_statWriteNs(0),
          m_statWriteMaxNs(0) {
}

void InMusicScreenWriter::enqueueControl(const QByteArray& block) {
    QMutexLocker lock(&m_mutex);
    m_control.append(block);
    m_wake.wakeOne();
}

void InMusicScreenWriter::submitFrame(const QImage& frame, qint32 flags) {
    QMutexLocker lock(&m_mutex);
    if (m_hasFrame && m_framesEnabled) {
        ++m_framesReplaced;
    }
    m_frame = frame;
    m_frameFlags = flags;
    m_hasFrame = true;
    if (m_framesEnabled) {
        m_wake.wakeOne();
    }
}

void InMusicScreenWriter::setFramesEnabled(bool enabled) {
    QMutexLocker lock(&m_mutex);
    if (enabled && !m_framesEnabled) {
        m_resetCanvas = true;
    }
    m_framesEnabled = enabled;
    m_wake.wakeOne();
}

void InMusicScreenWriter::stop() {
    QMutexLocker lock(&m_mutex);
    m_stop = true;
    m_wake.wakeOne();
}

void InMusicScreenWriter::run() {
    m_sinceStats.start();
    while (true) {
        QList<QByteArray> control;
        QImage frame;
        qint32 flags = 0;
        bool haveFrame = false;
        bool resetCanvas = false;
        bool stopping = false;
        {
            QMutexLocker lock(&m_mutex);
            while (!m_stop && m_control.isEmpty() && !(m_hasFrame && m_framesEnabled)) {
                m_wake.wait(&m_mutex);
            }
            control.swap(m_control);
            stopping = m_stop;
            if (!stopping && m_hasFrame && m_framesEnabled) {
                frame = std::move(m_frame);
                m_frame = QImage();
                flags = m_frameFlags;
                m_hasFrame = false;
                haveFrame = true;
                resetCanvas = std::exchange(m_resetCanvas, false);
            }
        }
        for (const QByteArray& block : std::as_const(control)) {
            write(block);
        }
        if (stopping) {
            return;
        }
        if (haveFrame) {
            if (resetCanvas) {
                m_encoder.reset();
                m_sinceEnabled.start();
                m_sinceFull.invalidate();
            }
            sendFrame(frame, flags);
        }
        if (m_sinceStats.elapsed() >= kStatsIntervalMs) {
            logStats();
        }
    }
}

void InMusicScreenWriter::sendFrame(const QImage& frame, qint32 flags) {
    // Debugging aid: with MIXXX_SCREEN_DUMP_DIR set, save what is sent to the
    // screen as a PNG every few seconds (on a separate thread, as PNG
    // compression is slow).
    static const QString dumpDir = qEnvironmentVariable("MIXXX_SCREEN_DUMP_DIR");
    if (!dumpDir.isEmpty() && (!m_sinceDump.isValid() || m_sinceDump.elapsed() >= kDumpIntervalMs)) {
        m_sinceDump.start();
        // The bytes are B,G,R when flags is 0; QImage reads RGB888 as R,G,B.
        const QImage copy = flags == 0 ? frame.rgbSwapped() : frame.copy();
        const QString path = QStringLiteral("%1/screen-%2.png")
                                     .arg(dumpDir,
                                             QDateTime::currentDateTime().toString(
                                                     QStringLiteral("HHmmss-zzz")));
        std::thread([copy, path]() { copy.save(path); }).detach();
    }

    const int fullInterval = m_sinceEnabled.elapsed() < kFullFrameBurstMs
            ? kFullFrameBurstIntervalMs
            : kFullFrameIntervalMs;
    const bool forceFull = !m_sinceFull.isValid() || m_sinceFull.elapsed() >= fullInterval;

    QElapsedTimer timer;
    timer.start();
    bool sentFull = false;
    const QList<QByteArray> blocks = m_encoder.encode(frame, forceFull, flags, &sentFull);
    m_statEncodeNs += timer.nsecsElapsed();

    timer.restart();
    for (const QByteArray& block : blocks) {
        if (block.isEmpty()) {
            continue;
        }
        write(block);
        ++m_statBlocks;
        m_statBytes += block.size();
    }
    const qint64 writeNs = timer.nsecsElapsed();
    m_statWriteNs += writeNs;
    m_statWriteMaxNs = std::max(m_statWriteMaxNs, writeNs);
    ++m_statFrames;
    if (sentFull) {
        ++m_statFullFrames;
        m_sinceFull.start();
    }
}

bool InMusicScreenWriter::write(const QByteArray& block) {
    if (m_failed) {
        return false;
    }
    QByteArray data = block;
    // The device parser drops a block header that straddles two transfer
    // completions. End every transfer with a short packet: if the length is a
    // multiple of the packet size, append an empty block (4 zero bytes).
    if (data.size() % 512 == 0) {
        data.append(4, '\0');
    }
    int transferred = 0;
    const int result = libusb_bulk_transfer(m_pHandle,
            m_endpoint,
            reinterpret_cast<unsigned char*>(data.data()),
            static_cast<int>(data.size()),
            &transferred,
            kWriteTimeoutMs);
    if (result == LIBUSB_ERROR_TIMEOUT) {
        kLogger.warning() << "Write timed out after" << transferred << "of" << data.size()
                          << "bytes";
        return false;
    }
    if (result < 0) {
        m_failed = true;
        emit failed(QStringLiteral("write: %1").arg(
                QString::fromLatin1(libusb_error_name(result))));
        return false;
    }
    return true;
}

void InMusicScreenWriter::logStats() {
    int replaced;
    {
        QMutexLocker lock(&m_mutex);
        replaced = std::exchange(m_framesReplaced, 0);
    }
    const double seconds = m_sinceStats.elapsed() / 1000.0;
    if (m_statFrames > 0) {
        kLogger.debug().nospace()
                << "frames " << m_statFrames / seconds << "/s (" << m_statFullFrames
                << " full, " << replaced << " skipped), " << m_statBlocks << " blocks, "
                << m_statBytes / 1024 / seconds << " KiB/s, encode "
                << m_statEncodeNs / 1000000.0 / m_statFrames << " ms/frame, write "
                << m_statWriteNs / 1000000.0 / m_statFrames << " ms/frame (max "
                << m_statWriteMaxNs / 1000000.0 << ")";
    }
    m_statWriteMaxNs = 0;
    m_statFrames = 0;
    m_statFullFrames = 0;
    m_statBlocks = 0;
    m_statBytes = 0;
    m_statEncodeNs = 0;
    m_statWriteNs = 0;
    m_sinceStats.restart();
}

// ---------------------------------------------------------------------------
// InMusicScreenController

InMusicScreenController::InMusicScreenController(libusb_context* pContext,
        libusb_device_handle* pHandle,
        const libusb_device_descriptor* pDescriptor,
        const InMusicScreenDevice& device)
        : Controller(usbString(pHandle, pDescriptor->iProduct)),
          m_pContext(pContext),
          m_pHandle(pHandle),
          m_device(device),
          m_pBulkReader(nullptr),
          m_pInterruptReader(nullptr),
          m_pWriter(nullptr),
          m_pKeepAliveTimer(nullptr),
          m_helloAcked(false),
          m_transportFailed(false),
          m_settleGeneration(0),
          m_rttCount(0),
          m_rttSumMs(0),
          m_rttMinMs(0),
          m_rttMaxMs(0)
#ifdef MIXXX_USE_QML
          ,
          m_warnedExtraScreen(false)
#endif
{
    m_manufacturer = usbString(pHandle, pDescriptor->iManufacturer);
    m_product = usbString(pHandle, pDescriptor->iProduct);
    m_serial = usbString(pHandle, pDescriptor->iSerialNumber);
    setInputDevice(true);
    setOutputDevice(true);
    m_clock.start();
}

InMusicScreenController::~InMusicScreenController() {
    if (isOpen()) {
        close();
    }
    if (m_pHandle) {
        libusb_close(m_pHandle);
        m_pHandle = nullptr;
    }
}

QString InMusicScreenController::mappingExtension() {
    return BULK_MAPPING_EXTENSION;
}

void InMusicScreenController::setMapping(std::shared_ptr<LegacyControllerMapping> pMapping) {
    m_pMutableMapping = pMapping;
    m_pMapping = downcastAndClone<LegacyHidControllerMapping>(pMapping.get());
#ifdef MIXXX_USE_QML
    m_screenIdentifier.clear();
    if (m_pMapping && !m_pMapping->getInfoScreens().isEmpty()) {
        m_screenIdentifier = m_pMapping->getInfoScreens().first().identifier;
        m_screenSize = m_pMapping->getInfoScreens().first().size;
    }
#endif
}

QList<LegacyControllerMapping::ScriptFileInfo> InMusicScreenController::getMappingScriptFiles() {
    return m_pMapping ? m_pMapping->getScriptFiles()
                      : QList<LegacyControllerMapping::ScriptFileInfo>{};
}

QList<std::shared_ptr<AbstractLegacyControllerSetting>>
InMusicScreenController::getMappingSettings() {
    return m_pMapping ? m_pMapping->getSettings()
                      : QList<std::shared_ptr<AbstractLegacyControllerSetting>>{};
}

#ifdef MIXXX_USE_QML
QList<LegacyControllerMapping::QMLModuleInfo> InMusicScreenController::getMappingModules() {
    return m_pMapping ? m_pMapping->getModules() : QList<LegacyControllerMapping::QMLModuleInfo>{};
}

QList<LegacyControllerMapping::ScreenInfo> InMusicScreenController::getMappingInfoScreens() {
    return m_pMapping ? m_pMapping->getInfoScreens()
                      : QList<LegacyControllerMapping::ScreenInfo>{};
}

void InMusicScreenController::sendScreenImage(
        const LegacyControllerMapping::ScreenInfo& screen, const QImage& frame) {
    // Called on the screen's rendering thread.
    if (screen.identifier != m_screenIdentifier) {
        if (!m_warnedExtraScreen.exchange(true)) {
            kLogger.warning() << "This device has one screen; ignoring frames for screen"
                              << screen.identifier << "(driving" << m_screenIdentifier << ")";
        }
        return;
    }
    InMusicScreenWriter* pWriter = m_pWriter;
    if (!pWriter || frame.isNull()) {
        return;
    }
    // With reversed="true" the renderer reads the framebuffer as B,G,R, which
    // is the device's native order (flags 0). Otherwise the bytes are R,G,B
    // and flag 0x2 tells the device to swap them.
    const qint32 flags = screen.reversedColor ? 0 : 0x2;
    if (frame.format() == QImage::Format_RGB888 || frame.format() == QImage::Format_BGR888) {
        pWriter->submitFrame(frame, flags);
    } else {
        pWriter->submitFrame(frame.convertToFormat(QImage::Format_RGB888), flags);
    }
}
#endif

bool InMusicScreenController::matchMapping(const MappingInfo& mapping) {
    for (const ProductInfo& product : mapping.getProducts()) {
        bool ok = false;
        if (product.vendor_id.toInt(&ok, 16) != m_device.vendorId || !ok) {
            continue;
        }
        if (product.product_id.toInt(&ok, 16) != m_device.productId || !ok) {
            continue;
        }
        if (product.interface_number.toInt(&ok, 16) != m_device.interfaceNumber || !ok) {
            continue;
        }
        return true;
    }
    return false;
}

int InMusicScreenController::open(const QString& resourcePath) {
    if (isOpen()) {
        qCWarning(m_logBase) << "Screen device" << getName() << "already open";
        return -1;
    }
    if (!m_pHandle) {
        m_pHandle = libusb_open_device_with_vid_pid(
                m_pContext, m_device.vendorId, m_device.productId);
    }
    if (!m_pHandle) {
        qCWarning(m_logBase) << "Unable to open screen device" << getName();
        return -1;
    }
    libusb_set_auto_detach_kernel_driver(m_pHandle, 1);
    const int claimed = libusb_claim_interface(m_pHandle, m_device.interfaceNumber);
    if (claimed < 0) {
        qCWarning(m_logBase) << "Cannot claim interface" << m_device.interfaceNumber << "of"
                             << getName() << ":" << libusb_error_name(claimed);
        return -1;
    }
    qCInfo(m_logBase) << "Claimed interface" << m_device.interfaceNumber << "of" << getName();

    m_transportFailed = false;
    m_helloAcked = false;
    m_fingerDown.clear();
    m_mouseFinger = kNoFinger;

    m_pWriter = new InMusicScreenWriter(m_pHandle, m_device.outEndpoint);
    m_pWriter->setObjectName(QStringLiteral("ScreenWriter %1").arg(getName()));
    connect(m_pWriter,
            &InMusicScreenWriter::failed,
            this,
            &InMusicScreenController::slotTransportFailed);
    m_pWriter->start(QThread::NormalPriority);

    m_pBulkReader = new InMusicScreenReader(m_pHandle, m_device.bulkInEndpoint, 16384, false);
    m_pInterruptReader = new InMusicScreenReader(
            m_pHandle, m_device.interruptInEndpoint, 64, true);
    for (InMusicScreenReader* pReader : {m_pBulkReader, m_pInterruptReader}) {
        pReader->setObjectName(QStringLiteral("ScreenReader %1").arg(getName()));
        connect(pReader,
                &InMusicScreenReader::blockReceived,
                this,
                &InMusicScreenController::slotBlockReceived);
        connect(pReader,
                &InMusicScreenReader::failed,
                this,
                &InMusicScreenController::slotTransportFailed);
        pReader->start(QThread::HighPriority);
    }

    sendSmex(QStringLiteral("smex.protocolversion"), QStringLiteral("1"));
    sendSmex(QStringLiteral("smex.version"), QString());
    sendSmex(QStringLiteral("smex.brightness.request"), QString());

    // Loading the QML scene blocks this thread for a few seconds. Say hello
    // afterwards, so the reply is handled at once instead of waiting behind
    // the load (and racing the hello retry).
    startEngine();
    applyMapping(resourcePath);

    sendHello();
    m_pKeepAliveTimer = new QTimer(this);
    m_pKeepAliveTimer->setInterval(kKeepAliveMs);
    connect(m_pKeepAliveTimer, &QTimer::timeout, this, &InMusicScreenController::slotKeepAlive);
    m_pKeepAliveTimer->start();
    setOpen(true);
    return 0;
}

int InMusicScreenController::close() {
    if (!isOpen()) {
        qCWarning(m_logBase) << "Screen device" << getName() << "already closed";
        return -1;
    }
    qCInfo(m_logBase) << "Shutting down screen device" << getName();
    if (m_pKeepAliveTimer) {
        m_pKeepAliveTimer->stop();
        delete m_pKeepAliveTimer;
        m_pKeepAliveTimer = nullptr;
    }
    ++m_settleGeneration;

    // Stop the screens first: their splash-off frames still go out.
    stopEngine();

    if (m_pWriter) {
        // Hand the screen back. smex.restart.standalone would also take the
        // whole unit (and its MIDI control surface) out of Computer Mode.
        m_pWriter->enqueueControl(pingBlock(kPingGoodbye));
    }
    stopTransport();

    const int released = libusb_release_interface(m_pHandle, m_device.interfaceNumber);
    if (released < 0) {
        qCWarning(m_logBase) << "Cannot release interface of" << getName() << ":"
                             << libusb_error_name(released);
    }
    libusb_close(m_pHandle);
    m_pHandle = nullptr;
    setOpen(false);
    return 0;
}

void InMusicScreenController::stopTransport() {
    if (m_pWriter) {
        m_pWriter->stop();
        m_pWriter->wait();
        InMusicScreenWriter* pWriter = m_pWriter;
        m_pWriter = nullptr;
        delete pWriter;
    }
    for (InMusicScreenReader** ppReader : {&m_pBulkReader, &m_pInterruptReader}) {
        if (*ppReader) {
            (*ppReader)->stop();
            (*ppReader)->wait();
            delete *ppReader;
            *ppReader = nullptr;
        }
    }
}

bool InMusicScreenController::sendBytes(const QByteArray& data) {
    if (!m_pWriter || data.isEmpty()) {
        return false;
    }
    m_pWriter->enqueueControl(data);
    return true;
}

void InMusicScreenController::send(const QList<int>& data, unsigned int length) {
    Q_UNUSED(length);
    QByteArray bytes;
    bytes.reserve(data.size());
    for (int datum : data) {
        bytes.append(static_cast<char>(datum));
    }
    sendBytes(bytes);
}

void InMusicScreenController::sendHello() {
    if (!m_pWriter) {
        return;
    }
    m_pWriter->enqueueControl(pingBlock(kPingHello));
    m_sinceHello.start();
    m_pingSentAtMs.clear();
}

void InMusicScreenController::logRttStats() {
    if (m_rttCount > 0) {
        qCInfo(m_logBase).nospace()
                << "ping round trip over " << m_rttCount << " pings: avg "
                << m_rttSumMs / m_rttCount << " ms, min " << m_rttMinMs << " ms, max "
                << m_rttMaxMs << " ms";
    }
    m_rttCount = 0;
    m_rttSumMs = 0;
    m_rttMinMs = 0;
    m_rttMaxMs = 0;
    m_sinceRttStats.start();
}

void InMusicScreenController::sendSmex(const QString& type, const QString& value) {
    if (!m_pWriter) {
        return;
    }
    QByteArray payload;
    appendString(&payload, type.toUtf8());
    appendString(&payload, value.toUtf8());
    m_pWriter->enqueueControl(makeBlock(kServiceSmex, payload));
}

void InMusicScreenController::slotKeepAlive() {
    if (m_transportFailed || !m_pWriter) {
        return;
    }
    if (!m_helloAcked) {
        if (m_sinceHello.elapsed() >= kHelloRetryMs) {
            qCInfo(m_logBase) << "No hello reply from" << getName() << "yet; sending hello again";
            sendHello();
        }
        return;
    }
    if (m_sincePong.elapsed() >= kPongTimeoutMs) {
        qCWarning(m_logBase) << "No ping reply from" << getName() << "for"
                             << m_sincePong.elapsed() << "ms; reconnecting";
        m_helloAcked = false;
        ++m_settleGeneration;
        m_pWriter->setFramesEnabled(false);
        sendHello();
        return;
    }
    m_pingSentAtMs.append(m_clock.elapsed());
    m_pWriter->enqueueControl(pingBlock(kPingPing));
    if (!m_sinceRttStats.isValid()) {
        m_sinceRttStats.start();
    } else if (m_sinceRttStats.elapsed() >= kStatsIntervalMs) {
        logRttStats();
    }
}

void InMusicScreenController::slotTransportFailed(const QString& error) {
    if (m_transportFailed) {
        return;
    }
    m_transportFailed = true;
    qCWarning(m_logBase) << "USB transfer failed on" << getName() << ":" << error
                         << "- the screen stays dark until the controller is re-enabled";
    if (m_pKeepAliveTimer) {
        m_pKeepAliveTimer->stop();
    }
}

void InMusicScreenController::slotBlockReceived(const QByteArray& payload) {
    if (payload.isEmpty()) {
        return;
    }
    const auto service = static_cast<quint8>(payload.at(0));
    const QByteArray body = payload.mid(1);
    switch (service) {
    case kServicePingPong:
        handlePingPong(body);
        break;
    case kServiceSmex:
        handleSmex(body);
        break;
    case kServiceTouch:
        handleTouch(body);
        break;
    default:
        qCDebug(m_logInput) << "Service" << service << "block from" << getName() << ":"
                            << body.toHex(' ');
        break;
    }
}

void InMusicScreenController::handlePingPong(const QByteArray& body) {
    if (body.size() < 5) {
        return;
    }
    const quint32 id = qFromLittleEndian<quint32>(body.constData());
    const auto type = static_cast<quint8>(body.at(4));
    if (id != kSessionId && type != kPongDeviceGoodbye) {
        qCDebug(m_logBase) << "PingPong reply for a foreign session id" << Qt::hex << id;
        return;
    }
    switch (type) {
    case kPongHello: {
        qCInfo(m_logBase) << getName() << "answered hello; first frame in" << kSettleMs << "ms";
        m_helloAcked = true;
        m_sincePong.start();
        m_pWriter->setFramesEnabled(false);
        const int generation = ++m_settleGeneration;
        QTimer::singleShot(kSettleMs, this, [this, generation]() {
            if (generation == m_settleGeneration && m_pWriter && m_helloAcked) {
                m_pWriter->setFramesEnabled(true);
            }
        });
        break;
    }
    case kPongPing:
        m_sincePong.start();
        // The device answers pings in order.
        if (!m_pingSentAtMs.isEmpty()) {
            const qint64 rttMs = m_clock.elapsed() - m_pingSentAtMs.takeFirst();
            m_rttMinMs = m_rttCount == 0 ? rttMs : std::min(m_rttMinMs, rttMs);
            m_rttMaxMs = std::max(m_rttMaxMs, rttMs);
            m_rttSumMs += rttMs;
            ++m_rttCount;
        }
        break;
    case kPongDeviceGoodbye:
        qCInfo(m_logBase) << getName() << "said goodbye";
        m_helloAcked = false;
        ++m_settleGeneration;
        m_pWriter->setFramesEnabled(false);
        break;
    default:
        break;
    }
}

void InMusicScreenController::handleSmex(const QByteArray& body) {
    qsizetype offset = 0;
    const QString type = readString(body, &offset);
    const QString value = readString(body, &offset);
    qCInfo(m_logBase) << getName() << "SMEX" << type << "=" << value;
}

void InMusicScreenController::handleTouch(const QByteArray& body) {
    if (body.size() < 24) {
        return;
    }
    const float x = readFloatLE(body.constData());
    const float y = readFloatLE(body.constData() + 4);
    const qint32 mods = qFromLittleEndian<qint32>(body.constData() + 8);
    const qint32 finger = qFromLittleEndian<qint32>(body.constData() + 12);
    const bool down = (mods & kJuceLeftButton) != 0;
    const bool wasDown = m_fingerDown.value(finger, false);
    m_fingerDown.insert(finger, down);
    if (down && !wasDown) {
        qCInfo(m_logBase) << "touch DOWN finger" << finger << "at" << x << y;
    } else if (!down && wasDown) {
        qCInfo(m_logBase) << "touch UP   finger" << finger << "at" << x << y;
    } else if (down && CmdlineArgs::Instance().getControllerDebug()) {
        qCDebug(m_logInput) << "touch move finger" << finger << "at" << x << y;
    }
    if (down || wasDown) {
        deliverTouchAsMouse(finger, down, wasDown, QPointF(x, y));
    }
}

void InMusicScreenController::deliverTouchAsMouse(
        qint32 finger, bool down, bool wasDown, QPointF devicePos) {
#ifdef MIXXX_USE_QML
    // The first finger down drives the mouse until it lifts; other fingers are
    // ignored. Mouse events are what MouseArea, TapHandler, buttons, sliders
    // and Flickable/ListView dragging respond to.
    QEvent::Type type;
    if (down && !wasDown) {
        if (m_mouseFinger != kNoFinger) {
            return;
        }
        m_mouseFinger = finger;
        type = QEvent::MouseButtonPress;
    } else if (finger != m_mouseFinger) {
        return;
    } else if (down) {
        type = QEvent::MouseMove;
    } else {
        type = QEvent::MouseButtonRelease;
        m_mouseFinger = kNoFinger;
    }

    const auto pEngine = getScriptEngine();
    if (!pEngine || m_screenIdentifier.isEmpty()) {
        return;
    }
    // Touch comes in the device's canvas pixels; the scene may be another size.
    QPointF pos = devicePos;
    if (m_screenSize.isValid() && m_device.width > 0 && m_device.height > 0) {
        pos.rx() *= static_cast<qreal>(m_screenSize.width()) / m_device.width;
        pos.ry() *= static_cast<qreal>(m_screenSize.height()) / m_device.height;
    }
    const Qt::MouseButton button = type == QEvent::MouseMove ? Qt::NoButton : Qt::LeftButton;
    const Qt::MouseButtons buttons = type == QEvent::MouseButtonRelease ? Qt::NoButton
                                                                        : Qt::LeftButton;
    QMouseEvent event(type, pos, pos, pos, button, buttons, Qt::NoModifier);
    // Flickable works out flick velocity from event timestamps.
    event.setTimestamp(static_cast<quint64>(m_clock.elapsed()));
    pEngine->deliverScreenInputEvent(m_screenIdentifier, &event);
#else
    Q_UNUSED(finger);
    Q_UNUSED(down);
    Q_UNUSED(wasDown);
    Q_UNUSED(devicePos);
#endif
}
