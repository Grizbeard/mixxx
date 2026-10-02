#pragma once

#include <QMap>
#include <memory>

#include "effects/backends/builtin/echoeffect.h"
#include "effects/backends/builtin/filtereffect.h"
#include "effects/backends/effectprocessor.h"
#include "util/class.h"
#include "util/samplebuffer.h"

// The Filter Echo chain preset, and the same chain with Reverb, as single
// effects. The signal runs through Filter, the filtered signal is sent into
// Echo or Reverb, and their output is added to it, as the chain adds the dry
// signal to Echo's output. Both reuse those effects' processing, so they sound
// the same as the chain. The meta knob sweeps the filter as Filter's does, a
// low pass to the left of centre and a high pass to the right, and turns up
// the send the further it goes either way, as the preset links them.

class ReverbEffect;
class ReverbGroupState;

namespace filtersend {

/// Copies every parameter of pFrom to the end of pManifest.
void addParameters(EffectManifest* pManifest, const EffectManifestPointer& pFrom);

} // namespace filtersend

class FilterEchoGroupState : public EffectState {
  public:
    explicit FilterEchoGroupState(const mixxx::EngineParameters& engineParameters);

    FilterGroupState filter;
    EchoGroupState echo;
    mixxx::SampleBuffer filtered;
};

class FilterEchoEffect : public EffectProcessorImpl<FilterEchoGroupState> {
  public:
    FilterEchoEffect() = default;
    ~FilterEchoEffect() override = default;

    static QString getId();
    static EffectManifestPointer getManifest();

    void loadEngineEffectParameters(
            const QMap<QString, EngineEffectParameterPointer>& parameters) override;

    void processChannel(
            FilterEchoGroupState* pState,
            const CSAMPLE* pInput,
            CSAMPLE* pOutput,
            const mixxx::EngineParameters& engineParameters,
            const EffectEnableState enableState,
            const GroupFeatureState& groupFeatures) override;

  private:
    QString debugString() const {
        return getId();
    }

    FilterEffect m_filter;
    EchoEffect m_echo;

    DISALLOW_COPY_AND_ASSIGN(FilterEchoEffect);
};

// Reverb's state and effect stay behind pointers, so that this header does not
// need the CAPS Reverb headers, which only mixxx-lib can see.

class FilterReverbGroupState : public EffectState {
  public:
    explicit FilterReverbGroupState(const mixxx::EngineParameters& engineParameters);
    ~FilterReverbGroupState() override;

    FilterGroupState filter;
    std::unique_ptr<ReverbGroupState> pReverb;
    mixxx::SampleBuffer filtered;
};

class FilterReverbEffect : public EffectProcessorImpl<FilterReverbGroupState> {
  public:
    FilterReverbEffect();
    ~FilterReverbEffect() override;

    static QString getId();
    static EffectManifestPointer getManifest();

    void loadEngineEffectParameters(
            const QMap<QString, EngineEffectParameterPointer>& parameters) override;

    void processChannel(
            FilterReverbGroupState* pState,
            const CSAMPLE* pInput,
            CSAMPLE* pOutput,
            const mixxx::EngineParameters& engineParameters,
            const EffectEnableState enableState,
            const GroupFeatureState& groupFeatures) override;

  private:
    QString debugString() const {
        return getId();
    }

    FilterEffect m_filter;
    std::unique_ptr<ReverbEffect> m_pReverb;

    DISALLOW_COPY_AND_ASSIGN(FilterReverbEffect);
};
