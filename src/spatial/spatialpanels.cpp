#include "spatial/spatialpanels.h"

#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QFontMetricsF>
#include <QPainter>
#include <QStackedWidget>
#include <QVBoxLayout>
#include <cmath>
#include <numeric>

#include "control/controlproxy.h"
#include "engine/spatial/enginespatialoutput.h"
#include "engine/spatial/spatialmath.h"
#include "moc_spatialpanels.cpp"
#include "spatial/spatialpresets.h"
#include "spatial/spatialstyle.h"

using namespace spatialstyle;

namespace spatialpanels {

QString beatLabel(double beats) {
    if (beats >= 1) {
        return QString::number(static_cast<int>(std::lround(beats)));
    }
    int numerator = static_cast<int>(std::lround(beats * 32));
    int denominator = 32;
    const int divisor = std::gcd(numerator, denominator);
    numerator /= divisor;
    denominator /= divisor;
    return QStringLiteral("%1/%2").arg(numerator).arg(denominator);
}

QString percent(double value) {
    return QStringLiteral("%1%").arg(static_cast<int>(std::lround(value * 100)));
}

QString orbitSpeed(double value) {
    const double degreesPerSecond = mixxx::spatial::SpatialSource::orbitDegreesPerSecond(value);
    if (degreesPerSecond == 0) {
        return QStringLiteral("0");
    }
    const double turn = 360 / std::abs(degreesPerSecond);
    return QStringLiteral("%1 %2 s")
            .arg(degreesPerSecond > 0 ? QObject::tr("CW") : QObject::tr("CCW"))
            .arg(turn, 0, 'f', turn < 10 ? 1 : 0);
}

QWidget* row(const QString& label, const QList<QWidget*>& widgets, QWidget* pParent) {
    auto* pRow = new QWidget(pParent);
    auto* pLayout = new QHBoxLayout(pRow);
    pLayout->setContentsMargins(0, 0, 0, 0);
    pLayout->setSpacing(4);
    auto* pLabel = new SpatialLabel(label, pRow);
    pLabel->setFixedWidth(64);
    pLayout->addWidget(pLabel);
    for (QWidget* pWidget : widgets) {
        pWidget->setParent(pRow);
        pLayout->addWidget(pWidget);
    }
    return pRow;
}

} // namespace spatialpanels

using namespace spatialpanels;

namespace {

QString degrees(double value) {
    return QStringLiteral("%1°").arg(static_cast<int>(std::lround(value)));
}

QString seconds(double value) {
    return value < 10 ? QStringLiteral("%1 s").arg(value, 0, 'f', 2)
                      : QStringLiteral("%1 s").arg(value, 0, 'f', 1);
}

QString milliseconds(double value) {
    return QStringLiteral("%1 ms").arg(static_cast<int>(std::lround(value)));
}

QString hertz(double value) {
    return value < 1000 ? QStringLiteral("%1 Hz").arg(static_cast<int>(std::lround(value)))
                        : QStringLiteral("%1 kHz").arg(value / 1000, 0, 'f', 1);
}

SpatialSlider* slider(const QString& group,
        const char* key,
        double min,
        double max,
        const QString& label,
        const QColor& accent,
        std::function<QString(double)> formatter = percent) {
    auto* pSlider = new SpatialSlider(group, key, min, max, label, Qt::Horizontal);
    pSlider->setAccent(accent);
    pSlider->setFormatter(std::move(formatter));
    return pSlider;
}

SpatialButton* toggle(const QString& group, const char* key, const QString& text, const QColor& accent) {
    auto* pButton = new SpatialButton(group, key, SpatialButton::Mode::Toggle, text);
    pButton->setAccent(accent);
    return pButton;
}

SpatialButton* select(const QString& group, const char* key, double value, const QString& text,
        const QColor& accent) {
    auto* pButton = new SpatialButton(group, key, SpatialButton::Mode::Select, text);
    pButton->setValue(value);
    pButton->setAccent(accent);
    return pButton;
}

// --- The FX rack ------------------------------------------------------------

QColor blend(const QColor& a, const QColor& b, double t) {
    return QColor::fromRgbF(static_cast<float>(a.redF() + (b.redF() - a.redF()) * t),
            static_cast<float>(a.greenF() + (b.greenF() - a.greenF()) * t),
            static_cast<float>(a.blueF() + (b.blueF() - a.blueF()) * t));
}

/// A faceplate: a brushed panel tinted with the unit's colour, a stripe of
/// it along the top, and rack screws in the corners.
class RackFace : public QWidget {
  public:
    RackFace(const QColor& accent, QWidget* pParent)
            : QWidget(pParent),
              m_accent(accent) {
    }

  protected:
    void paintEvent(QPaintEvent* pEvent) override {
        Q_UNUSED(pEvent);
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        const QRectF r = QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5);
        QLinearGradient fill(r.topLeft(), r.bottomLeft());
        fill.setColorAt(0, blend(kContainer.lighter(118), m_accent, 0.10));
        fill.setColorAt(1, blend(kContainer, m_accent, 0.04));
        p.setPen(QPen(kBorderDark, 1));
        p.setBrush(fill);
        p.drawRoundedRect(r, 3, 3);
        p.setPen(Qt::NoPen);
        p.setBrush(m_accent);
        p.drawRect(QRectF(r.left() + 3, r.top() + 1, r.width() - 6, 3));
        // Rack screws.
        for (const QPointF& at : {QPointF(r.left() + 9, r.top() + 13),
                     QPointF(r.right() - 9, r.top() + 13),
                     QPointF(r.left() + 9, r.bottom() - 9),
                     QPointF(r.right() - 9, r.bottom() - 9)}) {
            p.setPen(QPen(kBorderDark, 1));
            p.setBrush(QColor(0x3a, 0x3a, 0x3d));
            p.drawEllipse(at, 4, 4);
            p.setPen(QPen(QColor(0x1a, 0x1a, 0x1c), 1.2));
            p.drawLine(at + QPointF(-2.5, 0), at + QPointF(2.5, 0));
        }
    }

  private:
    QColor m_accent;
};

/// The unit's name on its faceplate.
class RackNameplate : public QWidget {
  public:
    RackNameplate(const QString& name, const QColor& accent, QWidget* pParent)
            : QWidget(pParent),
              m_name(name),
              m_accent(accent) {
        setFixedSize(132, 58);
    }

  protected:
    void paintEvent(QPaintEvent* pEvent) override {
        Q_UNUSED(pEvent);
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        p.setPen(kLabel);
        p.setFont(styleFont(10, true));
        p.drawText(QRectF(0, 4, width(), 16), Qt::AlignLeft | Qt::AlignVCenter, QObject::tr("SPATIAL"));
        p.setPen(m_accent);
        p.setFont(styleFont(24, true));
        p.drawText(QRectF(0, 18, width(), 36), Qt::AlignLeft | Qt::AlignVCenter, m_name);
    }

  private:
    QString m_name;
    QColor m_accent;
};

/// A section's caption on the faceplate: its name with a rule either side.
class RackCaption : public QWidget {
  public:
    RackCaption(const QString& text, const QColor& accent, QWidget* pParent)
            : QWidget(pParent),
              m_text(text),
              m_accent(accent) {
        setFixedHeight(18);
    }

  protected:
    void paintEvent(QPaintEvent* pEvent) override {
        Q_UNUSED(pEvent);
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        p.setFont(styleFont(10, true));
        const double textWidth = QFontMetricsF(p.font()).horizontalAdvance(m_text) + 14;
        const double left = (width() - textWidth) / 2;
        const double y = height() / 2.0;
        QColor rule = m_accent;
        rule.setAlphaF(0.45);
        p.setPen(QPen(rule, 1));
        p.drawLine(QPointF(4, y), QPointF(left, y));
        p.drawLine(QPointF(left + textWidth, y), QPointF(width() - 4, y));
        p.setPen(m_accent);
        p.drawText(rect(), Qt::AlignCenter, m_text);
    }

  private:
    QString m_text;
    QColor m_accent;
};

SpatialKnob* knob(const QString& group,
        const char* key,
        double min,
        double max,
        const QString& label,
        const QColor& accent,
        std::function<QString(double)> formatter = percent) {
    auto* pKnob = new SpatialKnob(group, QString::fromLatin1(key), min, max, label);
    pKnob->setAccent(accent);
    pKnob->setFormatter(std::move(formatter));
    return pKnob;
}

constexpr int kRackButtonHeight = 30;

/// A knob over its small buttons (or an empty row, so knobs line up).
QWidget* knobColumn(QWidget* pKnob, const QList<SpatialButton*>& buttons = {}) {
    auto* pColumn = new QWidget;
    auto* pLayout = new QVBoxLayout(pColumn);
    pLayout->setContentsMargins(0, 0, 0, 0);
    pLayout->setSpacing(4);
    pKnob->setParent(pColumn);
    pLayout->addWidget(pKnob, 1);
    if (buttons.isEmpty()) {
        pLayout->addSpacing(kRackButtonHeight);
    } else {
        auto* pRow = new QHBoxLayout();
        pRow->setSpacing(2);
        for (SpatialButton* pButton : buttons) {
            pButton->setParent(pColumn);
            pButton->setFixedHeight(kRackButtonHeight);
            pButton->setFontSize(11);
            pRow->addWidget(pButton);
        }
        pLayout->addLayout(pRow);
    }
    pColumn->setMinimumWidth(80);
    return pColumn;
}

/// A captioned group of knob columns.
QWidget* rackSection(const QString& title, const QList<QWidget*>& columns, const QColor& accent) {
    auto* pSection = new QWidget;
    // Wider sections stretch more, so every knob gets the same width.
    pSection->setProperty("columns", static_cast<int>(columns.size()));
    auto* pLayout = new QVBoxLayout(pSection);
    pLayout->setContentsMargins(0, 0, 0, 0);
    pLayout->setSpacing(2);
    pLayout->addWidget(new RackCaption(title, accent, pSection));
    auto* pRow = new QHBoxLayout();
    pRow->setSpacing(2);
    for (QWidget* pColumn : columns) {
        pColumn->setParent(pSection);
        pRow->addWidget(pColumn, 1);
    }
    pLayout->addLayout(pRow, 1);
    return pSection;
}

/// A faceplate: the nameplate and its big buttons on the left (if named),
/// then the sections side by side.
RackFace* rackFace(const QString& name,
        const QColor& accent,
        const QList<SpatialButton*>& plateButtons,
        const QList<QWidget*>& sections,
        QWidget* pParent) {
    auto* pFace = new RackFace(accent, pParent);
    auto* pLayout = new QHBoxLayout(pFace);
    pLayout->setContentsMargins(name.isEmpty() ? 14 : 22, 10, 14, 8);
    pLayout->setSpacing(14);
    if (!name.isEmpty()) {
        auto* pPlate = new QVBoxLayout();
        pPlate->setSpacing(6);
        pPlate->addWidget(new RackNameplate(name, accent, pFace));
        pPlate->addStretch(1);
        for (SpatialButton* pButton : plateButtons) {
            pButton->setParent(pFace);
            pButton->setFixedSize(132, 40);
            pPlate->addWidget(pButton);
        }
        pLayout->addLayout(pPlate);
    }
    for (QWidget* pSection : sections) {
        pSection->setParent(pFace);
        pLayout->addWidget(pSection, pSection->property("columns").toInt() > 0
                        ? pSection->property("columns").toInt()
                        : 1);
    }
    return pFace;
}

QList<QWidget*> shapeButtons(const QString& group, const QColor& accent) {
    QList<QWidget*> buttons;
    for (int shape = 0; shape < mixxx::spatial::kShapeCount; ++shape) {
        auto* pButton = select(group, "shape", shape, QString(), accent);
        pButton->setIcon([shape](QPainter& p, const QRectF& r, const QColor& c) {
            spatialicons::paintShape(p, r, c, shape);
        });
        pButton->setMinimumSize(52, 48);
        buttons.append(pButton);
    }
    return buttons;
}

QList<QWidget*> waveButtons(const QString& group, const QColor& accent) {
    QList<QWidget*> buttons;
    for (int wave = 0; wave < mixxx::spatial::kWaveCount; ++wave) {
        auto* pButton = select(group, "wave", wave, QString(), accent);
        pButton->setIcon([wave](QPainter& p, const QRectF& r, const QColor& c) {
            spatialicons::paintWave(p, r, c, wave);
        });
        pButton->setMinimumSize(52, 48);
        buttons.append(pButton);
    }
    return buttons;
}

} // namespace

// ---------------------------------------------------------------------------

SpatialPanel::SpatialPanel(QWidget* pParent, bool dim)
        : QWidget(pParent),
          m_dim(dim) {
}

void SpatialPanel::paintEvent(QPaintEvent* pEvent) {
    Q_UNUSED(pEvent);
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    paintContainer(p, QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5), m_dim ? kDim : kContainer);
}

SpatialLabel::SpatialLabel(const QString& text, QWidget* pParent)
        : QWidget(pParent),
          m_text(text),
          m_color(kLabel) {
    setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Fixed);
    setMinimumHeight(22);
}

void SpatialLabel::setText(const QString& text) {
    m_text = text;
    update();
}

void SpatialLabel::setColor(const QColor& color) {
    m_color = color;
    update();
}

QSize SpatialLabel::sizeHint() const {
    return {64, 22};
}

void SpatialLabel::paintEvent(QPaintEvent* pEvent) {
    Q_UNUSED(pEvent);
    QPainter p(this);
    p.setPen(m_color);
    p.setFont(styleFont(12, true));
    p.drawText(rect(), Qt::AlignCenter, m_text);
}

SpatialActionButton::SpatialActionButton(
        const QString& text, std::function<void()> action, QWidget* pParent)
        : SpatialTouchWidget(pParent),
          m_text(text),
          m_action(std::move(action)),
          m_accent(kHotOrange) {
    setMinimumSize(64, 40);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
}

void SpatialActionButton::setActive(bool active) {
    if (m_active != active) {
        m_active = active;
        update();
    }
}

void SpatialActionButton::setAccent(const QColor& accent) {
    m_accent = accent;
    update();
}

void SpatialActionButton::pointerPressed(QPointF position) {
    Q_UNUSED(position);
    update();
    if (m_action) {
        m_action();
    }
}

void SpatialActionButton::pointerReleased(QPointF position) {
    Q_UNUSED(position);
    update();
}

void SpatialActionButton::paintEvent(QPaintEvent* pEvent) {
    Q_UNUSED(pEvent);
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    paintButton(p, rect().adjusted(1, 1, -1, -1), m_active, m_pressed, m_accent);
    p.setPen(m_active ? QColor(Qt::black) : kLabel);
    p.setFont(styleFont(13, true));
    p.drawText(rect(), Qt::AlignCenter, m_text);
}

// ---------------------------------------------------------------------------

SpatialStemStrip::SpatialStemStrip(int deck, int slot, QWidget* pParent)
        : SpatialPanel(pParent),
          m_deck(deck),
          m_slot(slot) {
    const QString group = EngineSpatialOutput::sourceGroup(deck, slot);
    const QString deckGroup = QStringLiteral("[Channel%1]").arg(deck + 1);
    const QColor accent = deckColor(deck + 1);
    m_pStemCount = std::make_unique<PollingControlProxy>(
            deckGroup, "stem_count", ControlFlag::AllowMissingOrInvalid);
    m_pColor = std::make_unique<PollingControlProxy>(
            colorGroupForSource(deck, slot), "color", ControlFlag::AllowMissingOrInvalid);

    auto* pLayout = new QVBoxLayout(this);
    pLayout->setContentsMargins(4, 4, 4, 4);
    pLayout->setSpacing(3);

    m_pName = new SpatialLabel(QString(), this);
    pLayout->addWidget(m_pName);

    auto* pFaderRow = new QHBoxLayout();
    pFaderRow->setSpacing(2);
    m_pMeter = new SpatialMeter(group, "spatial_level", this);
    pFaderRow->addWidget(m_pMeter);
    auto* pVolume = new SpatialSlider(group, "volume", 0, 1, tr("VOL"), Qt::Vertical, this);
    pVolume->setAccent(accent);
    pVolume->setFormatter(percent);
    pFaderRow->addWidget(pVolume, 1);
    pLayout->addLayout(pFaderRow, 1);
    m_sliders.append(pVolume);

    auto* pPan = slider(group, "spatial_azimuth", -180, 180, tr("PAN"), accent, degrees);
    pPan->setBipolar(true);
    auto* pWidth = slider(group, "spatial_width", 0, 1, tr("WIDTH"), accent, [](double v) {
        return degrees(v * 180);
    });
    // SPEED: the stem's own orbit, stacking on any auto-pan.
    auto* pSpeed = slider(group, "spatial_orbit", -1, 1, tr("SPEED"), accent, orbitSpeed);
    pSpeed->setBipolar(true);
    for (SpatialSlider* pSlider : {pPan, pWidth, pSpeed}) {
        pLayout->addWidget(pSlider);
        m_sliders.append(pSlider);
    }

    auto* pAutoRow = new QHBoxLayout();
    pAutoRow->setSpacing(2);
    auto* pAuto = toggle(group, "spatial_autopan", tr("AUTO"), kUnitA);
    auto* pUnitA = select(group, "spatial_autopan_unit", 1, QStringLiteral("A"), kUnitA);
    auto* pUnitB = select(group, "spatial_autopan_unit", 2, QStringLiteral("B"), kUnitB);
    m_pAuto = pAuto;
    m_pUnit = std::make_unique<PollingControlProxy>(
            group, "spatial_autopan_unit", ControlFlag::AllowMissingOrInvalid);
    pAuto->setMinimumWidth(48);
    pUnitA->setMinimumWidth(26);
    pUnitB->setMinimumWidth(26);
    pAutoRow->addWidget(pAuto, 2);
    pAutoRow->addWidget(pUnitA, 1);
    pAutoRow->addWidget(pUnitB, 1);
    pLayout->addLayout(pAutoRow);
    auto* pOffset = slider(group, "spatial_autopan_offset", 0, 1, tr("OFFSET"), kUnitA);
    m_pOffset = pOffset;
    pLayout->addWidget(pOffset);
    m_sliders.append(pOffset);
    auto* pFrontRow = new QHBoxLayout();
    pFrontRow->setSpacing(2);
    // FX: the stem joins the Spatial FX unit (teal, like the FX tab).
    auto* pFx = toggle(group, "spatial_fx", tr("FX"), kTeal);
    auto* pFront = toggle(group, "spatial_front", tr("FRONT"), kHotOrange);
    pFrontRow->addWidget(pFx, 1);
    pFrontRow->addWidget(pFront, 1);
    pLayout->addLayout(pFrontRow);
    m_buttons = {pAuto, pUnitA, pUnitB, pFx, pFront};

    setMinimumWidth(104);
    poll();
}

void SpatialStemStrip::poll() {
    m_pMeter->poll();
    // AUTO and OFFSET take the colour of the unit the stem follows.
    const int unit = m_pUnit->get() > 1.5 ? 2 : 1;
    if (unit != m_unit) {
        m_unit = unit;
        m_pAuto->setAccent(unitColor(unit));
        m_pOffset->setAccent(unitColor(unit));
    }
    const bool stems = m_pStemCount->get() > 0;
    const int available = stems ? 2 : (m_slot == 1 ? 1 : 0);
    const double color = m_pColor->get();
    if (available == m_available && color == m_color) {
        return;
    }
    m_available = available;
    m_color = color;
    static const char* const kNames[] = {"DRUMS", "INST", "VOCAL"};
    static const QColor kColors[] = {kDrums, kInstruments, kVocals};
    // A stereo track plays as the Instruments source.
    m_pName->setText(available == 1 ? tr("TRACK") : QString::fromLatin1(kNames[m_slot]));
    m_pName->setColor(available == 0
                    ? kDisabled
                    : (stems && color > 0 ? QColor::fromRgb(static_cast<QRgb>(color))
                                           : kColors[m_slot]));
    for (SpatialSlider* pSlider : std::as_const(m_sliders)) {
        pSlider->setControlEnabled(available > 0);
    }
    // The stem volume does nothing for a stereo track.
    m_sliders.first()->setControlEnabled(available == 2);
    for (SpatialButton* pButton : std::as_const(m_buttons)) {
        pButton->setControlEnabled(available > 0);
    }
}

// ---------------------------------------------------------------------------

SpatialDeckPanel::SpatialDeckPanel(int deck, QWidget* pParent)
        : QWidget(pParent) {
    auto* pLayout = new QVBoxLayout(this);
    pLayout->setContentsMargins(0, 0, 0, 0);
    pLayout->setSpacing(4);

    auto* pHeader = new QHBoxLayout();
    auto* pTitle = new SpatialLabel(tr("DECK %1").arg(deck + 1), this);
    pTitle->setColor(deckColor(deck + 1));
    pHeader->addWidget(pTitle, 1);
    // All stems of the deck to Front (or all back) at once.
    QList<ControlProxy*> fronts;
    for (int slot = 0; slot < EngineSpatialOutput::kSlots; ++slot) {
        fronts.append(new ControlProxy(EngineSpatialOutput::sourceGroup(deck, slot),
                "spatial_front",
                this,
                ControlFlag::NoAssertIfMissing));
    }
    auto* pAllFront = new SpatialActionButton(tr("ALL FRONT"), [fronts]() {
        bool all = true;
        for (ControlProxy* pFront : fronts) {
            all = all && pFront->get() > 0;
        }
        for (ControlProxy* pFront : fronts) {
            pFront->set(all ? 0 : 1);
        }
    }, this);
    pAllFront->setMaximumWidth(120);
    pHeader->addWidget(pAllFront);
    pLayout->addLayout(pHeader);

    auto* pStrips = new QHBoxLayout();
    pStrips->setSpacing(4);
    for (int slot = 0; slot < EngineSpatialOutput::kSlots; ++slot) {
        auto* pStrip = new SpatialStemStrip(deck, slot, this);
        pStrips->addWidget(pStrip);
        m_strips.append(pStrip);
    }
    pLayout->addLayout(pStrips, 1);
}

void SpatialDeckPanel::poll() {
    for (SpatialStemStrip* pStrip : std::as_const(m_strips)) {
        pStrip->poll();
    }
}

// ---------------------------------------------------------------------------

SpatialAutopanPanel::SpatialAutopanPanel(int unit, SpatialPresetBank* pBank, QWidget* pParent)
        : SpatialPanel(pParent),
          m_group(QStringLiteral("[SpatialAutopan%1]").arg(unit)) {
    m_pSync = std::make_unique<PollingControlProxy>(
            m_group, "sync", ControlFlag::AllowMissingOrInvalid);
    auto* pLayout = new QVBoxLayout(this);
    pLayout->setContentsMargins(8, 8, 8, 8);
    pLayout->setSpacing(6);

    m_pPresets = new SpatialPresetBar(pBank, m_group, this);
    pLayout->addWidget(m_pPresets);

    const QColor accent = unitColor(unit);
    pLayout->addWidget(row(tr("SHAPE"), shapeButtons(m_group, accent), this));
    pLayout->addWidget(row(tr("WAVE"), waveButtons(m_group, accent), this));

    QList<QWidget*> rate;
    rate.append(toggle(m_group, "sync", tr("SYNC"), kHotOrange));
    for (double beats : mixxx::spatial::kBeatDivisions) {
        auto* pButton = select(m_group, "beats", beats, beatLabel(beats), accent);
        m_beatButtons.append(pButton);
        rate.append(pButton);
    }
    rate.append(toggle(m_group, "triplet", QStringLiteral("T"), accent));
    pLayout->addWidget(row(tr("BEATS"), rate, this));

    m_pSeconds = slider(m_group, "seconds", 0.05, 60, tr("SECONDS PER POINT"), accent, seconds);
    m_pSeconds->setCurve(SpatialSlider::Curve::Log);
    auto* pSize = slider(m_group, "size", 0, 1, tr("SIZE"), accent);
    auto* pReverse = toggle(m_group, "direction", tr("REVERSE"), accent);
    auto* pRetrigger = new SpatialButton(
            m_group, "retrigger", SpatialButton::Mode::Momentary, tr("RETRIG"));
    pRetrigger->setAccent(kHotOrange);
    pReverse->setMaximumWidth(110);
    pRetrigger->setMaximumWidth(110);
    pLayout->addWidget(row(tr("MOTION"), {m_pSeconds, pSize, pReverse, pRetrigger}, this));
    pLayout->addStretch(1);
    poll();
}

void SpatialAutopanPanel::poll() {
    m_pPresets->poll();
    const bool sync = m_pSync->get() > 0;
    for (SpatialButton* pButton : std::as_const(m_beatButtons)) {
        pButton->setControlEnabled(sync);
    }
    m_pSeconds->setControlEnabled(!sync);
}

// ---------------------------------------------------------------------------

SpatialDelayPanel::SpatialDelayPanel(QWidget* pParent)
        : QWidget(pParent) {
    const QString group = QStringLiteral("[SpatialDelay]");
    const QColor accent = kDelay;
    m_pSync = std::make_unique<PollingControlProxy>(
            group, "sync", ControlFlag::AllowMissingOrInvalid);

    // TIME: one knob, stepping through beat lengths when synced and in
    // milliseconds when not.
    auto* pBeats = knob(group, "beats", 1.0 / 16, 4, tr("TIME"), accent, beatLabel);
    pBeats->setSteps({1.0 / 16, 1.0 / 8, 3.0 / 16, 1.0 / 4, 3.0 / 8, 1.0 / 2, 3.0 / 4, 1, 2, 4});
    auto* pTimeMs = knob(group, "time_ms", 10, 4000, tr("TIME"), accent, milliseconds);
    pTimeMs->setLogCurve(true);
    m_pTime = new QStackedWidget;
    m_pTime->addWidget(pBeats);
    m_pTime->addWidget(pTimeMs);
    QWidget* pTime = rackSection(tr("TIME"),
            {knobColumn(m_pTime,
                    {toggle(group, "sync", tr("SYNC"), accent),
                            toggle(group, "triplet", QStringLiteral("T"), accent)})},
            accent);

    // PLACE: each echo sits on a point of the shape.
    auto* pShape = knob(group, "shape", 0, mixxx::spatial::kShapeCount - 1, tr("SHAPE"), accent);
    QList<double> shapes;
    for (int i = 0; i < mixxx::spatial::kShapeCount; ++i) {
        shapes.append(i);
    }
    pShape->setSteps(shapes);
    pShape->setValuePainter([](QPainter& p, const QRectF& r, const QColor& c, double v) {
        const double side = r.height();
        spatialicons::paintShape(p,
                QRectF(r.center().x() - side / 2, r.top(), side, side),
                c,
                static_cast<int>(std::lround(v)));
    });
    QWidget* pPlace = rackSection(tr("PLACE"),
            {knobColumn(pShape, {toggle(group, "direction", tr("REV"), accent)}),
                    knobColumn(knob(group, "size", 0, 1, tr("SIZE"), accent))},
            accent);

    // RHYTHM: polyrhythm against the shape, and the trance gate.
    auto* pPoly = knob(group, "poly_beats", 1.0 / 4, 4, tr("POLY"), accent, beatLabel);
    pPoly->setSteps({1.0 / 4, 1.0 / 2, 1, 2, 4});
    auto* pGate = knob(group, "gate_beats", 1.0 / 32, 1.0 / 2, tr("GATE"), accent, beatLabel);
    pGate->setSteps({1.0 / 32, 1.0 / 16, 1.0 / 8, 1.0 / 4, 1.0 / 2});
    QWidget* pRhythm = rackSection(tr("RHYTHM"),
            {knobColumn(pPoly,
                     {toggle(group, "poly", tr("ON"), accent),
                             toggle(group, "poly_triplet", QStringLiteral("T"), accent)}),
                    knobColumn(pGate, {toggle(group, "gate", tr("ON"), accent)}),
                    knobColumn(knob(group, "gate_duty", 0.05, 0.95, tr("DUTY"), accent)),
                    knobColumn(knob(group, "gate_smooth", 0, 1, tr("SMOOTH"), accent))},
            accent);

    auto* pLowCut = knob(group, "lowcut", 20, 1000, tr("LOW CUT"), accent, hertz);
    pLowCut->setLogCurve(true);
    QWidget* pTone = rackSection(tr("TONE"),
            {knobColumn(knob(group, "feedback", 0, 0.97, tr("FEEDBACK"), accent)),
                    knobColumn(knob(group, "tone", 0, 1, tr("TONE"), accent, [](double v) {
                        return hertz(1000.0 * std::pow(20.0, v));
                    })),
                    knobColumn(pLowCut)},
            accent);
    QWidget* pOutput = rackSection(tr("OUTPUT"),
            {knobColumn(knob(group, "to_reverb", 0, 1, tr("TO REVERB"), accent)),
                    knobColumn(knob(group, "level", 0, 1, tr("LEVEL"), accent))},
            accent);

    auto* pLayout = new QVBoxLayout(this);
    pLayout->setContentsMargins(0, 0, 0, 0);
    pLayout->addWidget(rackFace(tr("DELAY"),
            accent,
            {toggle(group, "enabled", tr("ON"), accent)},
            {pTime, pPlace, pRhythm, pTone, pOutput},
            this));
    poll();
}

void SpatialDelayPanel::poll() {
    m_pTime->setCurrentIndex(m_pSync->get() > 0 ? 0 : 1);
}

// ---------------------------------------------------------------------------

SpatialReverbPanel::SpatialReverbPanel(QWidget* pParent)
        : QWidget(pParent) {
    const QString group = QStringLiteral("[SpatialReverb]");
    const QColor accent = kReverb;

    auto* pPredelay = knob(group, "predelay_ms", 0, 500, tr("PRE-DELAY"), accent, milliseconds);
    QWidget* pInput = rackSection(tr("INPUT"),
            {knobColumn(knob(group, "direct", 0, 1, tr("DIRECT IN"), accent)),
                    knobColumn(pPredelay)},
            accent);
    auto* pDecay = knob(group, "decay", 0.5, 30, tr("DECAY"), accent, seconds);
    pDecay->setLogCurve(true);
    QWidget* pSpace = rackSection(tr("SPACE"),
            {knobColumn(pDecay),
                    knobColumn(knob(group, "size", 0, 1, tr("SIZE"), accent)),
                    knobColumn(knob(group, "diffusion", 0, 1, tr("DIFFUSION"), accent))},
            accent);
    auto* pLowCut = knob(group, "lowcut", 20, 1000, tr("LOW CUT"), accent, hertz);
    pLowCut->setLogCurve(true);
    QWidget* pColour = rackSection(tr("COLOUR"),
            {knobColumn(knob(group, "damping", 0, 1, tr("DAMPING"), accent)),
                    knobColumn(pLowCut),
                    knobColumn(knob(group, "modulation", 0, 1, tr("MOD"), accent))},
            accent);
    QWidget* pCharacter = rackSection(tr("CHARACTER"),
            {knobColumn(knob(group, "shimmer", 0, 1, tr("SHIMMER"), accent)),
                    knobColumn(knob(group, "duck", 0, 1, tr("DUCK"), accent))},
            accent);
    QWidget* pOutput = rackSection(tr("OUTPUT"),
            {knobColumn(knob(group, "level", 0, 1, tr("LEVEL"), accent))},
            accent);

    auto* pLayout = new QVBoxLayout(this);
    pLayout->setContentsMargins(0, 0, 0, 0);
    pLayout->addWidget(rackFace(tr("REVERB"),
            accent,
            {toggle(group, "enabled", tr("ON"), accent),
                    toggle(group, "freeze", tr("FREEZE"), accent)},
            {pInput, pSpace, pColour, pCharacter, pOutput},
            this));
}

// ---------------------------------------------------------------------------

SpatialFxPanel::SpatialFxPanel(
        SpatialPresetBank* pBank, UserSettingsPointer pConfig, QWidget* pParent)
        : SpatialPanel(pParent),
          m_pConfig(std::move(pConfig)) {
    auto* pLayout = new QVBoxLayout(this);
    pLayout->setContentsMargins(8, 8, 8, 8);
    pLayout->setSpacing(8);

    // Header: the unit selectors, each in its unit's colour, and the program
    // display (one preset list for delay and reverb together).
    auto* pHeader = new QHBoxLayout();
    pHeader->setSpacing(4);
    const QStringList names = {tr("DELAY"), tr("REVERB")};
    const QList<QColor> colors = {kDelay, kReverb};
    const QStringList groups = {QStringLiteral("[SpatialDelay]"), QStringLiteral("[SpatialReverb]")};
    for (int i = 0; i < names.size(); ++i) {
        auto* pTab = new SpatialActionButton(names[i], [this, i]() { showUnit(i); }, this);
        pTab->setAccent(colors[i]);
        pTab->setFixedWidth(150);
        m_unitTabs.append(pTab);
        pHeader->addWidget(pTab);
        m_unitEnabled.append(std::make_shared<PollingControlProxy>(
                groups[i], "enabled", ControlFlag::AllowMissingOrInvalid));
    }
    pHeader->addSpacing(16);
    m_pPresets = new SpatialPresetBar(pBank, QString(), this, SpatialPresetBar::Style::Display);
    m_pPresets->setHooks(spatialpresets::centreFxMacros, spatialpresets::bakeFxMacros);
    pHeader->addWidget(m_pPresets, 1);
    pLayout->addLayout(pHeader);

    // The selected unit's faceplate, beside the shared mix.
    auto* pRack = new QHBoxLayout();
    pRack->setSpacing(8);
    m_pContent = new QStackedWidget(this);
    m_pDelay = new SpatialDelayPanel(m_pContent);
    m_pReverb = new SpatialReverbPanel(m_pContent);
    m_pContent->addWidget(m_pDelay);
    m_pContent->addWidget(m_pReverb);
    pRack->addWidget(m_pContent, 1);

    const QString fx = QStringLiteral("[SpatialFX]");
    auto* pMix = knob(fx, "mix", 0, 1, tr("DRY / WET"), kRackMaster);
    QWidget* pMixSection = rackSection(tr("MIX"),
            {knobColumn(pMix,
                    {select(fx, "mix_mode", 0, tr("D/W"), kRackMaster),
                            select(fx, "mix_mode", 1, tr("D+W"), kRackMaster)})},
            kRackMaster);
    auto* pMaster = rackFace(QString(), kRackMaster, {}, {pMixSection}, this);
    pMaster->setFixedWidth(150);
    pRack->addWidget(pMaster);
    pLayout->addLayout(pRack, 1);
    showUnit(m_pConfig->getValue(ConfigKey("[SpatialWindow]", "fx_unit"), 0));
}

void SpatialFxPanel::showUnit(int index) {
    index = std::clamp(index, 0, m_pContent->count() - 1);
    m_unit = index;
    m_pContent->setCurrentIndex(index);
    for (int i = 0; i < m_unitTabs.size(); ++i) {
        m_unitTabs[i]->setActive(i == index);
    }
    // The program display takes the colour of the unit on show.
    m_pPresets->setAccent(index == 0 ? kDelay : kReverb);
    m_pConfig->setValue(ConfigKey("[SpatialWindow]", "fx_unit"), index);
}

void SpatialFxPanel::poll() {
    m_pPresets->poll();
    m_pDelay->poll();
    // Each selector shows whether its unit is on, whichever is on show.
    static const QString kNames[] = {tr("DELAY"), tr("REVERB")};
    for (int i = 0; i < m_unitTabs.size(); ++i) {
        const bool on = m_unitEnabled[i]->get() > 0;
        m_unitTabs[i]->setText(on ? tr("%1 · ON").arg(kNames[i]) : kNames[i]);
    }
}
