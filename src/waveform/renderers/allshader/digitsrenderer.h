#pragma once

#include <QColor>
#include <QStringList>
#include <vector>

#include "rendergraph/context.h"
#include "rendergraph/geometrynode.h"
#include "util/class.h"

namespace rendergraph {
class TexturedVertexUpdater;
} // namespace rendergraph

namespace allshader {
class DigitsRenderNode;
} // namespace allshader

class allshader::DigitsRenderNode : public rendergraph::GeometryNode {
  public:
    DigitsRenderNode();
    ~DigitsRenderNode();

    // An empty fontFamilies is Open Sans.
    void updateTexture(rendergraph::Context* pContext,
            float fontPointSize,
            float maxHeight,
            float devicePixelRatio,
            const QColor& color = Qt::white,
            const QStringList& fontFamilies = {});

    void update(
            float x,
            float y,
            bool multiLine,
            const QString& s1,
            const QString& s2);

    // Strings of digits, each with its top left corner at (x, y).
    struct Text {
        float x;
        float y;
        QString digits;
    };
    void update(const std::vector<Text>& texts);

    void clear();

    float height() const;
    float width(const QString& digits) const;

  private:
    float addVertices(rendergraph::TexturedVertexUpdater& vertexUpdater,
            float x,
            float y,
            const QString& s);

    int m_penWidth;
    float m_offset[13];
    float m_width[12];
    float m_fontPointSize{};
    float m_height{};
    float m_maxHeight{};
    float m_adjustedFontPointSize{};
    QColor m_color;
    QStringList m_fontFamilies;
    DISALLOW_COPY_AND_ASSIGN(DigitsRenderNode);
};
