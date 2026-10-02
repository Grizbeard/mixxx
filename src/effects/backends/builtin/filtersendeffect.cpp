#include "effects/backends/builtin/filtersendeffect.h"

#include "effects/backends/builtin/reverbeffect.h"
#include "effects/backends/effectmanifest.h"
#include "engine/effects/engineeffectparameter.h"
#include "util/defs.h"
#include "util/sample.h"

namespace {

const QString kSendId = QStringLiteral("send_amount");
const QString kDelayId = QStringLiteral("delay_time");

EffectManifestParameterPointer findParameter(
        const EffectManifestPointer& pManifest, const QString& id) {
    for (const auto& pParameter : pManifest->parameters()) {
        if (pParameter->id() == id) {
            return pParameter;
        }
    }
    DEBUG_ASSERT(!"no such parameter");
    return {};
}

/// The filter's parameters, then the send effect's. The send rises on both
/// sides of the meta knob's centre, as the Filter Echo preset links it.
EffectManifestPointer newFilterSendManifest(const EffectManifestPointer& pSendManifest) {
    EffectManifestPointer pManifest(new EffectManifest());
    pManifest->setAuthor("The Mixxx Team");
    pManifest->setVersion("1.0");
    pManifest->setEffectRampsFromDry(true);
    pManifest->setMetaknobDefault(0.5);
    filtersend::addParameters(pManifest.data(), FilterEffect::getManifest());
    filtersend::addParameters(pManifest.data(), pSendManifest);
    if (auto pSend = findParameter(pManifest, kSendId)) {
        pSend->setDefaultLinkType(EffectManifestParameter::LinkType::LinkedLeftRight);
        pSend->setRange(pSend->getMinimum(), 0, pSend->getMaximum());
    }
    return pManifest;
}

} // anonymous namespace

namespace filtersend {

void addParameters(EffectManifest* pManifest, const EffectManifestPointer& pFrom) {
    for (const auto& pParameter : pFrom->parameters()) {
        auto pCopy = pManifest->addParameter();
        pCopy->setId(pParameter->id());
        pCopy->setName(pParameter->name());
        pCopy->setShortName(pParameter->shortName());
        pCopy->setDescription(pParameter->description());
        pCopy->setValueScaler(pParameter->valueScaler());
        pCopy->setUnitsHint(pParameter->unitsHint());
        pCopy->setDefaultLinkType(pParameter->defaultLinkType());
        pCopy->setDefaultLinkInversion(pParameter->defaultLinkInversion());
        pCopy->setNeutralPointOnScale(pParameter->neutralPointOnScale());
        pCopy->setRange(pParameter->getMinimum(),
                pParameter->getDefault(),
                pParameter->getMaximum());
        for (const auto& step : pParameter->getSteps()) {
            pCopy->appendStep(step);
        }
    }
}

} // namespace filtersend

FilterEchoGroupState::FilterEchoGroupState(const mixxx::EngineParameters& engineParameters)
        : EffectState(engineParameters),
          filter(engineParameters),
          echo(engineParameters),
          filtered(kMaxEngineSamples) {
}

// static
QString FilterEchoEffect::getId() {
    return "org.mixxx.effects.filterecho";
}

// static
EffectManifestPointer FilterEchoEffect::getManifest() {
    EffectManifestPointer pManifest = newFilterSendManifest(EchoEffect::getManifest());
    pManifest->setId(getId());
    pManifest->setName(QObject::tr("Filter Echo"));
    pManifest->setShortName(QObject::tr("Flt Echo"));
    pManifest->setDescription(QObject::tr(
            "Filter, then an echo of what passes the filter.\n"
            "The meta knob sweeps a low pass filter to the left of centre and "
            "a high pass filter to the right, and sends more into the echo "
            "the further it turns. The echoes keep their filtering as they "
            "fade out, also when the filter opens again."));
    // The Filter Echo preset echoes one beat.
    if (auto pDelay = findParameter(pManifest, kDelayId)) {
        pDelay->setRange(pDelay->getMinimum(), 1.0, pDelay->getMaximum());
    }
    return pManifest;
}

void FilterEchoEffect::loadEngineEffectParameters(
        const QMap<QString, EngineEffectParameterPointer>& parameters) {
    m_filter.loadEngineEffectParameters(parameters);
    m_echo.loadEngineEffectParameters(parameters);
}

void FilterEchoEffect::processChannel(
        FilterEchoGroupState* pState,
        const CSAMPLE* pInput,
        CSAMPLE* pOutput,
        const mixxx::EngineParameters& engineParameters,
        const EffectEnableState enableState,
        const GroupFeatureState& groupFeatures) {
    CSAMPLE* pFiltered = pState->filtered.data();
    m_filter.processChannel(&pState->filter,
            pInput,
            pFiltered,
            engineParameters,
            enableState,
            groupFeatures);
    m_echo.processChannel(&pState->echo,
            pFiltered,
            pOutput,
            engineParameters,
            enableState,
            groupFeatures);
    // The send effect outputs only what it adds, as the chain would add
    // its input back.
    SampleUtil::add(pOutput, pFiltered, engineParameters.samplesPerBuffer());
}

FilterReverbGroupState::FilterReverbGroupState(const mixxx::EngineParameters& engineParameters)
        : EffectState(engineParameters),
          filter(engineParameters),
          pReverb(std::make_unique<ReverbGroupState>(engineParameters)),
          filtered(kMaxEngineSamples) {
}

FilterReverbGroupState::~FilterReverbGroupState() = default;

FilterReverbEffect::FilterReverbEffect()
        : m_pReverb(std::make_unique<ReverbEffect>()) {
}

FilterReverbEffect::~FilterReverbEffect() = default;

// static
QString FilterReverbEffect::getId() {
    return "org.mixxx.effects.filterreverb";
}

// static
EffectManifestPointer FilterReverbEffect::getManifest() {
    EffectManifestPointer pManifest = newFilterSendManifest(ReverbEffect::getManifest());
    pManifest->setId(getId());
    pManifest->setName(QObject::tr("Filter Reverb"));
    pManifest->setShortName(QObject::tr("Flt Verb"));
    pManifest->setAuthor("The Mixxx Team, CAPS Plugins");
    pManifest->setDescription(QObject::tr(
            "Filter, then a reverb of what passes the filter.\n"
            "The meta knob sweeps a low pass filter to the left of centre and "
            "a high pass filter to the right, and sends more into the reverb "
            "the further it turns. The reverb keeps its filtering as it "
            "fades out, also when the filter opens again."));
    return pManifest;
}

void FilterReverbEffect::loadEngineEffectParameters(
        const QMap<QString, EngineEffectParameterPointer>& parameters) {
    m_filter.loadEngineEffectParameters(parameters);
    m_pReverb->loadEngineEffectParameters(parameters);
}

void FilterReverbEffect::processChannel(
        FilterReverbGroupState* pState,
        const CSAMPLE* pInput,
        CSAMPLE* pOutput,
        const mixxx::EngineParameters& engineParameters,
        const EffectEnableState enableState,
        const GroupFeatureState& groupFeatures) {
    CSAMPLE* pFiltered = pState->filtered.data();
    m_filter.processChannel(&pState->filter,
            pInput,
            pFiltered,
            engineParameters,
            enableState,
            groupFeatures);
    m_pReverb->processChannel(pState->pReverb.get(),
            pFiltered,
            pOutput,
            engineParameters,
            enableState,
            groupFeatures);
    // The send effect outputs only what it adds, as the chain would add
    // its input back.
    SampleUtil::add(pOutput, pFiltered, engineParameters.samplesPerBuffer());
}
