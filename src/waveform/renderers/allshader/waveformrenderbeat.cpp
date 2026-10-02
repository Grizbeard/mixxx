#include "waveform/renderers/allshader/waveformrenderbeat.h"

#include <QDomNode>
#include <algorithm>

#include "engine/engine.h"
#include "moc_waveformrenderbeat.cpp"
#include "rendergraph/geometry.h"
#include "rendergraph/material/unicolormaterial.h"
#include "rendergraph/vertexupdaters/vertexupdater.h"
#include "skin/legacy/skincontext.h"
#include "track/track.h"
#include "waveform/renderers/waveformwidgetrenderer.h"
#include "waveform/waveform.h"
#include "waveform/waveformwidgetfactory.h"
#include "widget/wskincolor.h"

using namespace rendergraph;

namespace {

constexpr int kBeatsPerBar = 4;
constexpr float kDownbeatWidth = 2.f;
constexpr float kDefaultBarNumberFontSize = 9.f;
// The bar numbers' height, at most, as a part of the waveform's.
constexpr float kBarNumberMaxHeight = 0.3f;
// Between a downbeat and its number, and on either side of a number when
// deciding how many fit.
constexpr float kBarNumberGap = 3.f;

// Rounding down, also for the beats before the first marker (b > 0).
int floorDiv(int a, int b) {
    return a / b - ((a % b != 0) && (a < 0) ? 1 : 0);
}

int floorMod(int a, int b) {
    return a - floorDiv(a, b) * b;
}

QColor colorFromSkin(const SkinContext& skinContext,
        const QDomNode& node,
        const QString& name) {
    const QString value = skinContext.selectString(node, name);
    if (value.isEmpty()) {
        return QColor();
    }
    return WSkinColor::getCorrectColor(QColor(value)).toRgb();
}

} // namespace

namespace allshader {

WaveformRenderBeat::WaveformRenderBeat(WaveformWidgetRenderer* waveformWidget,
        ::WaveformRendererAbstract::PositionSource type)
        : ::WaveformRendererAbstract(waveformWidget),
          m_barNumberFontSize(kDefaultBarNumberFontSize),
          m_isSlipRenderer(type == ::WaveformRendererAbstract::Slip) {
    initForRectangles<UniColorMaterial>(0);
    {
        auto pNode = std::make_unique<GeometryNode>();
        m_pDownbeatsNode = pNode.get();
        m_pDownbeatsNode->initForRectangles<UniColorMaterial>(0);
        appendChildNode(std::move(pNode));
    }
    {
        auto pNode = std::make_unique<DigitsRenderNode>();
        m_pBarNumbersNode = pNode.get();
        appendChildNode(std::move(pNode));
    }
    setUsePreprocess(true);
}

void WaveformRenderBeat::setup(const QDomNode& node, const SkinContext& skinContext) {
    m_color = QColor(skinContext.selectString(node, QStringLiteral("BeatColor")));
    m_color = WSkinColor::getCorrectColor(m_color).toRgb();

    // No DownbeatColor, no bars: a skin that does not know about them looks
    // as it always has.
    m_downbeatColor = colorFromSkin(skinContext, node, QStringLiteral("DownbeatColor"));
    m_barNumberColor = colorFromSkin(skinContext, node, QStringLiteral("BarNumberColor"));
    if (!m_barNumberColor.isValid()) {
        m_barNumberColor = m_downbeatColor;
    }
    // A CSS-style list, e.g. 'Cascadia Mono','DejaVu Sans Mono',monospace
    m_barNumberFontFamilies.clear();
    const QString fonts = skinContext.selectString(node, QStringLiteral("BarNumberFont"));
    for (QString family : fonts.split(QChar(','), Qt::SkipEmptyParts)) {
        family = family.trimmed();
        family.remove(QChar('\''));
        family.remove(QChar('"'));
        if (!family.isEmpty()) {
            m_barNumberFontFamilies.append(family);
        }
    }
    m_barNumberFontSize = skinContext.selectFloat(
            node, QStringLiteral("BarNumberSize"), kDefaultBarNumberFontSize);
}

void WaveformRenderBeat::draw(QPainter* painter, QPaintEvent* event) {
    Q_UNUSED(painter);
    Q_UNUSED(event);
    DEBUG_ASSERT(false);
}

void WaveformRenderBeat::preprocess() {
    if (!preprocessInner()) {
        clear();
    }
}

void WaveformRenderBeat::clear() {
    geometry().allocate(0);
    markDirtyGeometry();
    m_pDownbeatsNode->geometry().allocate(0);
    m_pDownbeatsNode->markDirtyGeometry();
    m_pBarNumbersNode->clear();
}

bool WaveformRenderBeat::preprocessInner() {
    const TrackPointer trackInfo = m_waveformRenderer->getTrackInfo();

    if (!trackInfo || (m_isSlipRenderer && !m_waveformRenderer->isSlipActive())) {
        return false;
    }

    const bool isStemTrack = trackInfo && trackInfo->hasStem() &&
            trackInfo->getWaveform() && trackInfo->getWaveform()->hasStem();
    const bool splitStemTracks = isStemTrack &&
            WaveformWidgetFactory::instance()->isStemSplitTracks();

    auto positionType = m_isSlipRenderer ? ::WaveformRendererAbstract::Slip
                                         : ::WaveformRendererAbstract::Play;

    mixxx::BeatsPointer trackBeats = trackInfo->getBeats();
    if (!trackBeats) {
        return false;
    }

#ifndef __SCENEGRAPH__
    int alpha = m_waveformRenderer->getBeatGridAlpha();
    if (alpha == 0) {
        return false;
    }
    m_color.setAlphaF(alpha / 100.0f);
#endif

    if (!m_color.alpha()) {
        // Don't render the beatgrid lines is there are fully transparent
        return false;
    }

    const float devicePixelRatio = m_waveformRenderer->getDevicePixelRatio();

    const double trackSamples = m_waveformRenderer->getTrackSamples();
    if (trackSamples <= 0.0) {
        return false;
    }

    const double firstDisplayedPosition =
            m_waveformRenderer->getFirstDisplayedPosition(positionType);
    const double lastDisplayedPosition =
            m_waveformRenderer->getLastDisplayedPosition(positionType);

    const auto startPosition = mixxx::audio::FramePos::fromEngineSamplePos(
            firstDisplayedPosition * trackSamples);
    const auto endPosition = mixxx::audio::FramePos::fromEngineSamplePos(
            lastDisplayedPosition * trackSamples);

    if (!startPosition.isValid() || !endPosition.isValid()) {
        return false;
    }

    const float rendererBreadth = m_waveformRenderer->getBreadth();
    const bool showBars = m_downbeatColor.isValid() && m_downbeatColor.alpha() > 0;

    // The beats on screen, and the first one's number counted from the grid's
    // first marker, which bars are counted from.
    // Note that we could also count them with
    //   trackBeats->numBeatsInRange(startPosition, endPosition);
    // but there have been reports of that method failing with a DEBUG_ASSERT.
    m_beatXs.clear();
    auto it = trackBeats->iteratorFrom(startPosition);
    const int firstBeatIndex = (showBars && it != trackBeats->cend())
            ? it - trackBeats->cfirstmarker()
            : 0;
    for (; it != trackBeats->cend() && *it <= endPosition; ++it) {
        double beatPosition = it->toEngineSamplePos();
        double xBeatPoint =
                m_waveformRenderer->transformSamplePositionInRendererWorld(
                        beatPosition, positionType);

        xBeatPoint = qRound(xBeatPoint * devicePixelRatio) / devicePixelRatio;
        m_beatXs.push_back(static_cast<float>(xBeatPoint));
    }

    // The first beat shown that is a downbeat; every kBeatsPerBar-th after it.
    const int firstDownbeat = floorMod(-firstBeatIndex, kBeatsPerBar);
    const auto isDownbeat = [&](int i) {
        return showBars && i >= firstDownbeat && (i - firstDownbeat) % kBeatsPerBar == 0;
    };
    const int numBeats = static_cast<int>(m_beatXs.size());
    int numDownbeats = 0;
    if (showBars && firstDownbeat < numBeats) {
        numDownbeats = (numBeats - firstDownbeat + kBeatsPerBar - 1) / kBeatsPerBar;
    }

    const int numVerticesPerLine = 6; // 2 triangles
    const int numBoxesPerBeat = (m_isSlipRenderer && splitStemTracks)
            ? mixxx::kMaxSupportedStems
            : 1;
    const int reservedBeats = (numBeats - numDownbeats) * numVerticesPerLine * numBoxesPerBeat;
    const int reservedDownbeats = numDownbeats * numVerticesPerLine * numBoxesPerBeat;
    geometry().allocate(reservedBeats);
    m_pDownbeatsNode->geometry().allocate(reservedDownbeats);

    VertexUpdater beatsUpdater{
            geometry().vertexDataAs<Geometry::Point2D>()};
    VertexUpdater downbeatsUpdater{
            m_pDownbeatsNode->geometry().vertexDataAs<Geometry::Point2D>()};

    const float boxBreadth = splitStemTracks
            ? rendererBreadth / static_cast<float>(mixxx::kMaxSupportedStems)
            : rendererBreadth;

    const auto addLine = [&](VertexUpdater& vertexUpdater, float x1, float x2) {
        if (m_isSlipRenderer && splitStemTracks) {
            for (int stemIdx = 0; stemIdx < mixxx::kMaxSupportedStems; ++stemIdx) {
                const float posy1 = stemIdx * boxBreadth;
                const float posy2 = posy1 + boxBreadth / 2.f;
                vertexUpdater.addRectangle({x1, posy1}, {x2, posy2});
            }
        } else {
            vertexUpdater.addRectangle({x1, 0.f},
                    {x2, m_isSlipRenderer ? rendererBreadth / 2 : rendererBreadth});
        }
    };

    for (int i = 0; i < numBeats; ++i) {
        const float x1 = m_beatXs[i];
        if (isDownbeat(i)) {
            addLine(downbeatsUpdater, x1, x1 + kDownbeatWidth);
        } else {
            addLine(beatsUpdater, x1, x1 + 1.f);
        }
    }
    markDirtyGeometry();
    m_pDownbeatsNode->markDirtyGeometry();

    DEBUG_ASSERT(reservedBeats == beatsUpdater.index());
    DEBUG_ASSERT(reservedDownbeats == downbeatsUpdater.index());

    material().setUniform(1, m_color);
    markDirtyMaterial();
    if (showBars) {
        m_pDownbeatsNode->material().setUniform(1, m_downbeatColor);
        m_pDownbeatsNode->markDirtyMaterial();
    }

    if (!showBars || numDownbeats == 0 || !m_barNumberColor.isValid() ||
            m_barNumberColor.alpha() == 0) {
        m_pBarNumbersNode->clear();
        return true;
    }

    // Bar 1 starts at the first marker; the bars before it get no number.
    const float textBreadth = m_isSlipRenderer ? rendererBreadth / 2 : rendererBreadth;
    m_pBarNumbersNode->updateTexture(m_waveformRenderer->getContext(),
            m_barNumberFontSize,
            textBreadth * kBarNumberMaxHeight,
            devicePixelRatio,
            m_barNumberColor,
            m_barNumberFontFamilies);

    // Number every bar if they fit, else every 2nd, 4th, ... bar.
    const int lastBar = floorDiv(firstBeatIndex + numBeats - 1, kBeatsPerBar) + 1;
    const float numberWidth =
            m_pBarNumbersNode->width(QString::number(std::max(lastBar, 1))) +
            2 * kBarNumberGap;
    const float barWidth = numBeats > 1
            ? (m_beatXs.back() - m_beatXs.front()) / (numBeats - 1) * kBeatsPerBar
            : 0.f;
    int step = 1;
    while (step < (1 << 16) && step * barWidth < numberWidth) {
        step *= 2;
    }

    m_barNumbers.clear();
    for (int i = firstDownbeat; i < numBeats; i += kBeatsPerBar) {
        const int bar = floorDiv(firstBeatIndex + i, kBeatsPerBar) + 1;
        if (bar < 1 || (bar - 1) % step != 0) {
            continue;
        }
        m_barNumbers.push_back(DigitsRenderNode::Text{
                m_beatXs[i] + kDownbeatWidth + kBarNumberGap,
                0.f,
                QString::number(bar)});
    }
    m_pBarNumbersNode->update(m_barNumbers);

    return true;
}

} // namespace allshader
