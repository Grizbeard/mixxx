#pragma once

#include <QColor>
#include <QStringList>
#include <vector>

#include "rendergraph/geometrynode.h"
#include "util/class.h"
#include "waveform/renderers/allshader/digitsrenderer.h"
#include "waveform/renderers/waveformrendererabstract.h"

class QDomNode;
class SkinContext;

namespace allshader {
class WaveformRenderBeat;
} // namespace allshader

// The beat grid, drawn by this node itself. A skin that sets DownbeatColor
// also gets bars: every fourth beat, counted from the grid's first marker,
// drawn wider in that colour and numbered along the top (BarNumberColor,
// BarNumberFont, BarNumberSize), by two child nodes drawn on top of the beats.
class allshader::WaveformRenderBeat final
        : public QObject,
          public ::WaveformRendererAbstract,
          public rendergraph::GeometryNode {
    Q_OBJECT
  public:
    explicit WaveformRenderBeat(WaveformWidgetRenderer* waveformWidget,
            ::WaveformRendererAbstract::PositionSource type =
                    ::WaveformRendererAbstract::Play);

    // Pure virtual from WaveformRendererAbstract, not used
    void draw(QPainter* painter, QPaintEvent* event) override final;

    void setup(const QDomNode& node, const SkinContext& skinContext) override;

    // Virtuals for rendergraph::Node
    void preprocess() override;

  public slots:
    void setColor(const QColor& color) {
        m_color = color;
    }

  private:
    QColor m_color;
    QColor m_downbeatColor;
    QColor m_barNumberColor;
    QStringList m_barNumberFontFamilies;
    float m_barNumberFontSize;
    bool m_isSlipRenderer;

    rendergraph::GeometryNode* m_pDownbeatsNode;
    DigitsRenderNode* m_pBarNumbersNode;

    // Kept between frames, so drawing one allocates nothing.
    std::vector<float> m_beatXs;
    std::vector<DigitsRenderNode::Text> m_barNumbers;

    bool preprocessInner();
    void clear();

    DISALLOW_COPY_AND_ASSIGN(WaveformRenderBeat);
};
