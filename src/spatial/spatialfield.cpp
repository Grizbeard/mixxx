#include "spatial/spatialfield.h"

#include <QDataStream>
#include <QDateTime>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPointingDevice>
#include <QTouchEvent>
#include <algorithm>
#include <cmath>

#include "control/controlproxy.h"
#include "engine/spatial/enginespatialoutput.h"
#include "engine/spatial/spatialmath.h"
#include "moc_spatialfield.cpp"
#include "spatial/spatialstyle.h"

using namespace spatialstyle;
using namespace mixxx::spatial;

namespace {

constexpr double kStemDotRadius = 12;
constexpr double kTrackDotRadius = 16;
constexpr double kGrabRadius = 30;
constexpr int kMouseId = -2;
constexpr qint64 kDoubleTapMs = 350;

// The decks' bands of lanes, from the outside in: a band each, with three
// nested lanes for stems (DRUMS, INST, VOCAL) or one for a stereo track.
// The speakers sit on the unit ring, just outside the outermost lane; the
// four bands fill the room down to 0.2 of the ring, with a little more room
// between bands than between a band's lanes.
constexpr double kOuterLane = 0.94;
constexpr double kLaneSpacing = 0.0615;
constexpr double kBandWidth = 0.209;
constexpr double kSpeakerDotRadius = 4.5;

double laneRadius(int deck, int slot, bool stems) {
    const double outer = kOuterLane - deck * kBandWidth;
    return stems ? outer - slot * kLaneSpacing : outer - kLaneSpacing;
}

const char* const kSlotLetters[] = {"D", "I", "V"};

std::unique_ptr<PollingControlProxy> makePoll(const QString& group, const QString& key) {
    return std::make_unique<PollingControlProxy>(group, key, ControlFlag::AllowMissingOrInvalid);
}

bool fromTouchScreen(const QMouseEvent* pEvent) {
    const QPointingDevice* pDevice = pEvent->pointingDevice();
    return pDevice && pDevice->type() == QInputDevice::DeviceType::TouchScreen;
}

} // namespace

SpatialField::SpatialField(int decks, QWidget* pParent)
        : QWidget(pParent),
          m_decks(decks) {
    setAttribute(Qt::WA_AcceptTouchEvents);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
    setMinimumSize(360, 360);

    const QString spatial = QStringLiteral("[Spatial]");
    m_pSpeakerCount = makePoll(spatial, "speaker_count");
    m_pLayoutCustom = makePoll(spatial, "layout_custom");
    m_pChannelCount = makePoll(spatial, "channel_count");
    m_pLfEnabled = makePoll(spatial, "lf_routed");
    m_pHeadphones = makePoll(spatial, "headphone_spatial");
    for (int i = 0; i < mixxx::spatial::kMaxSpeakers; ++i) {
        m_pSpeakerAzimuth[i] = makePoll(spatial, QStringLiteral("speaker_%1_azimuth").arg(i + 1));
    }
    for (int c = 0; c < mixxx::spatial::kMaxOutputChannels; ++c) {
        m_pVu[c] = makePoll(spatial, QStringLiteral("vu_meter_%1").arg(c + 1));
    }
    for (int u = 0; u < 2; ++u) {
        const QString group = QStringLiteral("[SpatialAutopan%1]").arg(u + 1);
        m_pAutopanShape[u] = makePoll(group, "shape");
        m_pAutopanSize[u] = makePoll(group, "size");
        m_pAutopanPosition[u] = makePoll(group, "position");
    }
    for (int k = 0; k < 8; ++k) {
        m_pEchoLevel[k] = makePoll("[SpatialDelay]", QStringLiteral("point_level_%1").arg(k + 1));
    }
    m_pDelayShape = makePoll("[SpatialDelay]", "shape");
    m_pDelaySize = makePoll("[SpatialDelay]", "size");
    m_pDelayEnabled = makePoll("[SpatialDelay]", "enabled");

    m_loaded.assign(decks, false);
    m_stems.assign(decks, false);
    for (int deck = 0; deck < decks; ++deck) {
        m_pStemCount.push_back(makePoll(QStringLiteral("[Channel%1]").arg(deck + 1), "stem_count"));
        m_pTrackLoaded.push_back(
                makePoll(QStringLiteral("[Channel%1]").arg(deck + 1), "track_loaded"));
        for (int slot = 0; slot < EngineSpatialOutput::kSlots; ++slot) {
            const QString group = EngineSpatialOutput::sourceGroup(deck, slot);
            Source source;
            source.deck = deck;
            source.slot = slot;
            source.pX = makePoll(group, "spatial_x");
            source.pY = makePoll(group, "spatial_y");
            source.pLevel = makePoll(group, "spatial_level");
            source.pActive = makePoll(group, "spatial_active");
            source.pAzimuth = makePoll(group, "spatial_azimuth");
            source.pWidth = makePoll(group, "spatial_width");
            source.pAutopan = makePoll(group, "spatial_autopan");
            source.pUnit = makePoll(group, "spatial_autopan_unit");
            source.pFront = makePoll(group, "spatial_front");
            source.pFrontBlend = makePoll(group, "spatial_front_blend");
            source.pSend = makePoll(group, "spatial_fx");
            source.pSetAzimuth = new ControlProxy(group, "spatial_azimuth", this,
                    ControlFlag::NoAssertIfMissing);
            source.pSetFront = new ControlProxy(group, "spatial_front", this,
                    ControlFlag::NoAssertIfMissing);
            m_sources.push_back(std::move(source));
        }
    }
    poll();
}

SpatialField::~SpatialField() = default;

double SpatialField::ringRadius() const {
    // Room outside the ring for the speaker numbers and FRONT.
    return std::min(width(), height()) / 2.0 - 34;
}

QPointF SpatialField::toScreen(QPointF unit) const {
    const double r = ringRadius();
    return {width() / 2.0 + unit.x() * r, height() / 2.0 - unit.y() * r};
}

QPointF SpatialField::dotPosition(const Source& source) const {
    return source.position * source.lane;
}

double SpatialField::dotRadius(const Source& source) const {
    return m_stems[source.deck] ? kStemDotRadius : kTrackDotRadius;
}

QPointF SpatialField::toUnit(QPointF screen) const {
    const double r = std::max(1.0, ringRadius());
    return {(screen.x() - width() / 2.0) / r, (height() / 2.0 - screen.y()) / r};
}

void SpatialField::poll() {
    QByteArray state;
    QDataStream out(&state, QIODevice::WriteOnly);

    m_speakers = std::clamp(static_cast<int>(std::lround(m_pSpeakerCount->get())),
            mixxx::spatial::kMinSpeakers,
            mixxx::spatial::kMaxSpeakers);
    m_channels = static_cast<int>(m_pChannelCount->get());
    if (m_channels > 0) {
        m_speakers = std::min(m_speakers, m_channels);
    }
    m_lf = m_pLfEnabled->get() > 0;
    const auto defaults = SpeakerLayout::defaultAzimuths(m_speakers);
    const bool custom = m_pLayoutCustom->get() > 0;
    for (int i = 0; i < m_speakers; ++i) {
        m_azimuths[i] = custom ? m_pSpeakerAzimuth[i]->get() : defaults[i];
        out << m_azimuths[i];
    }
    // Only the LF meter is drawn here (the speakers are plain dots); it is
    // quantised so an idle meter doesn't repaint.
    m_vu[m_speakers] = std::round(m_pVu[m_speakers]->get() * 64) / 64;
    out << m_vu[m_speakers];
    m_headphones = m_pHeadphones->get() > 0;
    out << m_speakers << m_lf << m_headphones;

    for (int deck = 0; deck < m_decks; ++deck) {
        m_stems[deck] = m_pStemCount[deck]->get() > 0;
        m_loaded[deck] = m_pTrackLoaded[deck]->get() > 0;
        out << m_stems[deck] << m_loaded[deck];
    }
    for (Source& source : m_sources) {
        const bool stems = m_stems[source.deck];
        // A stereo track plays as the INST source, on the deck's one lane.
        source.active = source.pActive->get() > 0 && (stems || source.slot == 1);
        source.shown = source.active || (m_loaded[source.deck] && (stems || source.slot == 1));
        source.lane = laneRadius(source.deck, source.slot, stems);
        source.azimuth = source.pAzimuth->get();
        source.width = source.pWidth->get();
        source.autopan = source.pAutopan->get() > 0;
        source.unit = std::clamp(static_cast<int>(std::lround(source.pUnit->get())), 1, 2);
        source.front = source.pFront->get() > 0;
        source.level = std::round(source.pLevel->get() * 32) / 32;
        if (source.active) {
            source.position = QPointF(source.pX->get(), source.pY->get());
        } else {
            const Point p = pointAtAzimuth(source.azimuth, 1);
            source.position = QPointF(p.x, p.y);
        }
        out << source.active << source.shown << source.position << source.width
            << source.autopan << source.unit << source.front << source.level;
    }

    bool echo = false;
    if (m_pDelayEnabled->get() > 0) {
        for (const Source& source : m_sources) {
            echo = echo || (source.active && source.pSend->get() > 0);
        }
    }
    m_echoVisible = echo;
    out << echo;
    for (int k = 0; k < 8; ++k) {
        m_echoLevel[k] = echo ? std::round(m_pEchoLevel[k]->get() * 32) / 32 : 0.0;
        out << m_echoLevel[k];
    }
    out << m_pDelayShape->get() << m_pDelaySize->get();
    for (int u = 0; u < 2; ++u) {
        out << m_pAutopanShape[u]->get() << m_pAutopanSize[u]->get();
    }

    if (state != m_lastState) {
        m_lastState = state;
        update();
    }
}

int SpatialField::sourceAt(QPointF screen, bool* pOnLane) const {
    const auto taken = [this](int index) {
        for (const Grab& g : m_grabs) {
            if (g.source == index) {
                return true;
            }
        }
        return false;
    };
    // A dot under the finger first.
    int best = -1;
    double bestDistance = kGrabRadius;
    for (int i = 0; i < static_cast<int>(m_sources.size()); ++i) {
        const Source& source = m_sources[i];
        if (!source.shown || taken(i)) {
            continue;
        }
        const double distance = QLineF(screen, toScreen(dotPosition(source))).length();
        if (distance < bestDistance) {
            best = i;
            bestDistance = distance;
        }
    }
    if (best >= 0) {
        *pOnLane = false;
        return best;
    }
    // Else the lane under the finger: the nearest, within half a band, so
    // every touch on a band (and in the gaps between) finds a lane.
    const double radius = radiusOf({toUnit(screen).x(), toUnit(screen).y()});
    double bestGap = kBandWidth / 2;
    for (int i = 0; i < static_cast<int>(m_sources.size()); ++i) {
        const Source& source = m_sources[i];
        if (!source.shown || taken(i)) {
            continue;
        }
        const double gap = std::abs(radius - source.lane);
        if (gap < bestGap) {
            best = i;
            bestGap = gap;
        }
    }
    *pOnLane = best >= 0;
    return best;
}

void SpatialField::grab(int id, QPointF screen) {
    bool onLane = false;
    const int index = sourceAt(screen, &onLane);
    if (index < 0) {
        return;
    }
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    if (index == m_lastTapSource && now - m_lastTapMs < kDoubleTapMs) {
        toggleFront(index);
        m_lastTapSource = -1;
        return;
    }
    m_lastTapSource = index;
    m_lastTapMs = now;
    // On a dot the drag is relative; on the lane the dot jumps to the finger.
    m_grabs.insert(id,
            Grab{index, onLane ? QPointF() : toScreen(dotPosition(m_sources[index])) - screen});
    if (onLane) {
        drag(id, screen);
    }
    m_selected = index;
    emit sourceTouched(m_sources[index].deck, m_sources[index].slot);
    update();
}

void SpatialField::drag(int id, QPointF screen) {
    const auto it = m_grabs.constFind(id);
    if (it == m_grabs.constEnd()) {
        return;
    }
    Source& source = m_sources[it->source];
    const QPointF unit = toUnit(screen + it->offset);
    const Point p{unit.x(), unit.y()};
    if (source.front) {
        source.pSetFront->set(0);
    }
    // The angle pans the stem (with auto-pan it turns the shape).
    if (radiusOf(p) > 0.02) {
        source.pSetAzimuth->set(azimuthOf(p));
    }
}

void SpatialField::release(int id) {
    m_grabs.remove(id);
    update();
}

void SpatialField::toggleFront(int index) {
    Source& source = m_sources[index];
    source.pSetFront->set(source.front ? 0 : 1);
}

bool SpatialField::event(QEvent* pEvent) {
    switch (pEvent->type()) {
    case QEvent::TouchBegin:
    case QEvent::TouchUpdate:
    case QEvent::TouchEnd:
    case QEvent::TouchCancel: {
        auto* pTouch = static_cast<QTouchEvent*>(pEvent);
        for (const QEventPoint& point : pTouch->points()) {
            switch (point.state()) {
            case QEventPoint::Pressed:
                grab(point.id(), point.position());
                break;
            case QEventPoint::Updated:
                drag(point.id(), point.position());
                break;
            case QEventPoint::Released:
                release(point.id());
                break;
            default:
                break;
            }
        }
        if (pEvent->type() == QEvent::TouchCancel || pEvent->type() == QEvent::TouchEnd) {
            m_grabs.clear();
        }
        pEvent->accept();
        return true;
    }
    default:
        return QWidget::event(pEvent);
    }
}

void SpatialField::mousePressEvent(QMouseEvent* pEvent) {
    if (!fromTouchScreen(pEvent) && pEvent->button() == Qt::LeftButton) {
        grab(kMouseId, pEvent->position());
    }
}

void SpatialField::mouseDoubleClickEvent(QMouseEvent* pEvent) {
    mousePressEvent(pEvent);
}

void SpatialField::mouseMoveEvent(QMouseEvent* pEvent) {
    if (!fromTouchScreen(pEvent)) {
        drag(kMouseId, pEvent->position());
    }
}

void SpatialField::mouseReleaseEvent(QMouseEvent* pEvent) {
    if (!fromTouchScreen(pEvent)) {
        release(kMouseId);
    }
}

void SpatialField::paintLanes(QPainter& p) {
    const QPointF centre(width() / 2.0, height() / 2.0);
    const double r = ringRadius();
    for (int deck = 0; deck < m_decks; ++deck) {
        QColor color = deckColor(deck + 1);
        color.setAlphaF(m_loaded[deck] ? 0.32 : 0.10);
        p.setPen(QPen(color, m_loaded[deck] ? 1.6 : 1.0));
        p.setBrush(Qt::NoBrush);
        const int lanes = m_stems[deck] ? EngineSpatialOutput::kSlots : 1;
        double innermost = 1;
        for (int slot = 0; slot < lanes; ++slot) {
            const double lane = laneRadius(deck, m_stems[deck] ? slot : 1, m_stems[deck]);
            p.drawEllipse(centre, lane * r, lane * r);
            innermost = lane;
        }
        // The deck's number where its band meets the front-left diagonal.
        const Point at = pointAtAzimuth(-45, innermost - kLaneSpacing * 0.55);
        color.setAlphaF(m_loaded[deck] ? 0.9 : 0.3);
        p.setPen(color);
        p.setFont(styleFont(10, true));
        const QPointF label = toScreen(QPointF(at.x, at.y));
        p.drawText(QRectF(label.x() - 8, label.y() - 7, 16, 14), Qt::AlignCenter,
                QString::number(deck + 1));
    }
}

void SpatialField::paintSpeakers(QPainter& p) {
    // Each speaker: a small grey dot on the ring, its number outside.
    for (int i = 0; i < m_speakers; ++i) {
        const Point unit = pointAtAzimuth(m_azimuths[i], 1.0);
        const QPointF centre = toScreen(QPointF(unit.x, unit.y));
        p.setPen(Qt::NoPen);
        p.setBrush(QColor(0x80, 0x80, 0x80));
        p.drawEllipse(centre, kSpeakerDotRadius, kSpeakerDotRadius);
        p.setPen(kLabel);
        p.setFont(styleFont(11, true));
        const QPointF labelAt = centre + QPointF(unit.x * 16, -unit.y * 16);
        p.drawText(QRectF(labelAt - QPointF(12, 9), QSizeF(24, 18)), Qt::AlignCenter,
                QString::number(i + 1));
    }
}

void SpatialField::paintLfMeter(QPainter& p) {
    if (m_lf) {
        // The LF feed: a meter in the corner.
        const QRectF box(width() - 70, height() - 44, 60, 32);
        paintContainer(p, box, kDim);
        p.setPen(kLabel);
        p.setFont(styleFont(11, true));
        p.drawText(box.adjusted(6, 0, 0, 0), Qt::AlignLeft | Qt::AlignVCenter, QStringLiteral("LF"));
        const double level = std::clamp(m_vu[m_speakers], 0.0, 1.0);
        const QRectF well(box.left() + 26, box.top() + 11, 28, 10);
        p.setPen(Qt::NoPen);
        p.setBrush(kBar);
        p.drawRect(well);
        p.setBrush(kHotOrange);
        p.drawRect(QRectF(well.left(), well.top(), well.width() * level, well.height()));
    }
}

void SpatialField::paintPaths(QPainter& p) {
    // Each auto-pan unit's shape, as each enrolled stem sees it (rotated by
    // its pan), drawn once per distinct rotation.
    QList<QString> drawn;
    for (const Source& source : m_sources) {
        if (!source.autopan || !source.active) {
            continue;
        }
        const int rotation = static_cast<int>(std::lround(source.azimuth));
        const QString key = QStringLiteral("%1/%2/%3").arg(source.unit).arg(rotation).arg(source.lane);
        if (drawn.contains(key)) {
            continue;
        }
        drawn.append(key);
        const auto shape = static_cast<Shape>(std::clamp(
                static_cast<int>(std::lround(m_pAutopanShape[source.unit - 1]->get())),
                0,
                kShapeCount - 1));
        // On the stem's lane: the lane is its ring.
        const double size = m_pAutopanSize[source.unit - 1]->get() * source.lane;
        QColor color = unitColor(source.unit);
        color.setAlphaF(0.45);
        if (shape == Shape::Random) {
            // No fixed path: a dotted ring where it may land.
            const double r = size * ringRadius();
            p.setPen(QPen(color, 1.5, Qt::DotLine));
            p.setBrush(Qt::NoBrush);
            p.drawEllipse(QPointF(width() / 2.0, height() / 2.0), r, r);
            continue;
        }
        const int points = shapePointCount(shape);
        QPainterPath path;
        constexpr int kSamples = 240;
        for (int s = 0; s <= kSamples; ++s) {
            Point q = shapeAt(shape, static_cast<double>(s) * points / kSamples);
            q = rotate({q.x * size, q.y * size}, source.azimuth);
            const QPointF screen = toScreen(QPointF(q.x, q.y));
            if (s == 0) {
                path.moveTo(screen);
            } else {
                path.lineTo(screen);
            }
        }
        // Solid and faint: a dashed antialiased stroke of this length costs
        // several milliseconds a frame on the GUI thread.
        // A cosmetic (1 px) pen takes Qt's fast antialiased line path.
        color.setAlphaF(0.3);
        QPen pathPen(color, 1);
        pathPen.setCosmetic(true);
        p.setPen(pathPen);
        p.setBrush(Qt::NoBrush);
        p.drawPath(path);
        color.setAlphaF(0.45);
        p.setPen(Qt::NoPen);
        p.setBrush(color);
        for (int k = 0; k < points; ++k) {
            Point q = shapeAt(shape, k);
            q = rotate({q.x * size, q.y * size}, source.azimuth);
            p.drawEllipse(toScreen(QPointF(q.x, q.y)), 3, 3);
        }
    }
    if (m_echoVisible) {
        // The delay's points, numbered in echo order, lit by their echoes.
        const auto shape = static_cast<Shape>(std::clamp(
                static_cast<int>(std::lround(m_pDelayShape->get())), 0, kShapeCount - 1));
        const double size = m_pDelaySize->get();
        const int points = std::min(shapePointCount(shape), 8);
        p.setFont(styleFont(9, true));
        for (int k = 0; k < points; ++k) {
            const Point q = shapeAt(shape, k);
            const QPointF at = toScreen(QPointF(q.x * size, q.y * size));
            const double level = std::clamp(m_echoLevel[k] * 2, 0.0, 1.0);
            QColor ring = kPlayPos;
            ring.setAlphaF(0.3 + 0.7 * level);
            if (level > 0.02) {
                QColor fill = kPlayPos;
                fill.setAlphaF(0.45 * level);
                p.setBrush(fill);
            } else {
                p.setBrush(Qt::NoBrush);
            }
            p.setPen(QPen(ring, 1.5));
            p.drawEllipse(at, 10, 10);
            p.setPen(ring);
            p.drawText(QRectF(at.x() - 10, at.y() - 7, 20, 14), Qt::AlignCenter,
                    QString::number(k + 1));
        }
    }
}

const QPixmap& SpatialField::glowSprite(int deck, double radius) {
    const qreal ratio = devicePixelRatioF();
    const int key = deck * 1000 + static_cast<int>(std::lround(radius * ratio));
    auto it = m_glows.find(key);
    if (it == m_glows.end()) {
        const int side = static_cast<int>(std::ceil(2 * radius * ratio));
        QPixmap sprite(side, side);
        sprite.fill(Qt::transparent);
        QPainter p(&sprite);
        p.setRenderHint(QPainter::Antialiasing);
        const QPointF centre(side / 2.0, side / 2.0);
        QRadialGradient glow(centre, side / 2.0);
        glow.setColorAt(0, deckColor(deck + 1));
        glow.setColorAt(1, QColor(0, 0, 0, 0));
        p.setPen(Qt::NoPen);
        p.setBrush(glow);
        p.drawEllipse(centre, side / 2.0, side / 2.0);
        it = m_glows.insert(key, sprite);
    }
    return it.value();
}

void SpatialField::paintSource(QPainter& p, const Source& source, bool selected) {
    const QPointF position = dotPosition(source);
    const QPointF centre = toScreen(position);
    const QColor deck = deckColor(source.deck + 1);
    const double alpha = source.active ? 1.0 : 0.4;
    const double dot = dotRadius(source);

    // Width: the stem's L and R either side of the centre, on its arc.
    const Point unit{position.x(), position.y()};
    const double radius = radiusOf(unit);
    if (source.active && radius > 0.08 && source.width > 0.01) {
        const double az = azimuthOf(unit);
        const double half = source.width * 90;
        const double r = radius * ringRadius();
        const QRectF arcBox(width() / 2.0 - r, height() / 2.0 - r, 2 * r, 2 * r);
        QColor arc = deck;
        arc.setAlphaF(0.55);
        p.setPen(QPen(arc, 4, Qt::SolidLine, Qt::RoundCap));
        p.setBrush(Qt::NoBrush);
        // Qt angles: counter-clockwise from 3 o'clock, in 1/16 degrees.
        const double startQt = 90 - (az + half);
        p.drawArc(arcBox, static_cast<int>(startQt * 16), static_cast<int>(2 * half * 16));
        p.setFont(styleFont(9, true));
        p.setPen(arc);
        for (const auto& [side, offset] : {std::pair{"L", -half}, std::pair{"R", half}}) {
            const Point tick = pointAtAzimuth(az + offset, radius);
            const QPointF at = toScreen(QPointF(tick.x, tick.y));
            p.drawText(QRectF(at.x() - 8, at.y() - 7, 16, 14), Qt::AlignCenter, side);
        }
    }

    // Level glow: the deck's glow sprite, drawn at the level.
    if (source.active && source.level > 0.01) {
        const QPixmap& sprite = glowSprite(source.deck, dot * 2.2);
        const double half = dot * 2.2;
        p.save();
        p.setOpacity(std::min(0.7, source.level));
        p.drawPixmap(QRectF(centre.x() - half, centre.y() - half, 2 * half, 2 * half),
                sprite,
                QRectF(sprite.rect()));
        p.restore();
    }

    QColor fill = deck;
    fill.setAlphaF(source.active ? 0.95 : 0.0);
    QColor ring = deck;
    ring.setAlphaF(alpha);
    p.setPen(QPen(selected ? QColor(Qt::white) : ring, selected ? 2.5 : 2));
    p.setBrush(fill);
    p.drawEllipse(centre, dot, dot);

    // Stems by letter; a stereo track by its deck number.
    p.setFont(styleFont(m_stems[source.deck] ? 11 : 13, true));
    p.setPen(source.active ? QColor(Qt::black) : ring);
    p.drawText(QRectF(centre.x() - dot, centre.y() - dot, 2 * dot, 2 * dot),
            Qt::AlignCenter,
            m_stems[source.deck] ? QString::fromLatin1(kSlotLetters[source.slot])
                                 : QString::number(source.deck + 1));
    if (source.front) {
        p.setFont(styleFont(9, true));
        p.setPen(kHotOrange);
        p.drawText(QRectF(centre.x() - dot * 1.6, centre.y() - dot * 1.7, 12, 11),
                Qt::AlignCenter,
                QStringLiteral("F"));
    }
    if (source.autopan) {
        p.setPen(QPen(ring, 1.2, Qt::DotLine));
        p.setBrush(Qt::NoBrush);
        p.drawEllipse(centre, dot + 4, dot + 4);
    }
}

void SpatialField::paintEvent(QPaintEvent* pEvent) {
    Q_UNUSED(pEvent);
    QByteArray key;
    {
        QDataStream out(&key, QIODevice::WriteOnly);
        out << size() << devicePixelRatioF() << m_speakers << m_channels << m_headphones;
        for (int i = 0; i < m_speakers; ++i) {
            out << m_azimuths[i];
        }
        for (int deck = 0; deck < m_decks; ++deck) {
            out << m_stems[deck] << m_loaded[deck];
        }
    }
    if (key != m_backgroundKey || m_background.isNull()) {
        const qreal ratio = devicePixelRatioF();
        m_background = QPixmap(size() * ratio);
        m_background.setDevicePixelRatio(ratio);
        QPainter background(&m_background);
        background.setRenderHint(QPainter::Antialiasing);
        paintBackground(background);
        m_backgroundKey = key;
    }
    QPainter p(this);
    p.drawPixmap(0, 0, m_background);
    p.setRenderHint(QPainter::Antialiasing);
    paintLfMeter(p);
    paintPaths(p);
    // Inactive first, so playing stems sit on top.
    for (int pass = 0; pass < 2; ++pass) {
        for (int i = 0; i < static_cast<int>(m_sources.size()); ++i) {
            const Source& source = m_sources[i];
            if (source.shown && source.active == (pass == 1)) {
                paintSource(p, source, i == m_selected);
            }
        }
    }
}

void SpatialField::paintBackground(QPainter& p) {
    p.fillRect(rect(), kWindow);
    paintContainer(p, QRectF(rect()).adjusted(1, 1, -1, -1), kDim);

    const QPointF centre(width() / 2.0, height() / 2.0);
    const double r = ringRadius();
    // The floor, without an outline: the speakers mark its edge.
    QRadialGradient floor(centre, r);
    floor.setColorAt(0, QColor(0x1e, 0x1e, 0x20));
    floor.setColorAt(1, QColor(0x10, 0x10, 0x11));
    p.setPen(Qt::NoPen);
    p.setBrush(floor);
    p.drawEllipse(centre, r, r);
    p.setPen(QPen(QColor(0x2a, 0x2a, 0x2a), 1, Qt::DotLine));
    p.setBrush(Qt::NoBrush);
    p.drawLine(QPointF(centre.x(), centre.y() - r), QPointF(centre.x(), centre.y() + r));
    p.drawLine(QPointF(centre.x() - r, centre.y()), QPointF(centre.x() + r, centre.y()));
    p.setPen(kLabelDim);
    p.setFont(styleFont(11, true));
    p.drawText(QRectF(centre.x() - 40, centre.y() - r - 30, 80, 16), Qt::AlignCenter,
            QStringLiteral("FRONT"));

    if (m_channels <= 0) {
        p.setPen(m_headphones ? kPlayPos : kHotOrange);
        p.setFont(styleFont(13, true));
        p.drawText(QRectF(centre.x() - r, centre.y() + r / 2 - 20, 2 * r, 40),
                Qt::AlignCenter | Qt::TextWordWrap,
                m_headphones ? tr("Headphone monitoring of a virtual ring")
                             : tr("Spatial output not assigned (Preferences > Sound Hardware)"));
    }

    paintLanes(p);
    paintSpeakers(p);
}
