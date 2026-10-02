#include "effects/backends/builtin/filtersendeffect.h"

#include <gtest/gtest.h>

#include <QMap>
#include <QSet>
#include <cmath>
#include <random>

#include "effects/backends/effectmanifest.h"
#include "engine/effects/engineeffectparameter.h"
#include "engine/effects/groupfeaturestate.h"
#include "util/sample.h"
#include "util/samplebuffer.h"

namespace {

constexpr mixxx::audio::SampleRate kSampleRate(48000);
constexpr SINT kFrames = 512;
constexpr SINT kSamples = kFrames * 2;

using Parameters = QMap<QString, EngineEffectParameterPointer>;

Parameters newParameters(const EffectManifestPointer& pManifest) {
    Parameters parameters;
    for (const auto& pManifestParameter : pManifest->parameters()) {
        parameters.insert(pManifestParameter->id(),
                EngineEffectParameterPointer(
                        new EngineEffectParameter(pManifestParameter)));
    }
    return parameters;
}

EffectManifestParameterPointer findParameter(
        const EffectManifestPointer& pManifest, const QString& id) {
    for (const auto& pParameter : pManifest->parameters()) {
        if (pParameter->id() == id) {
            return pParameter;
        }
    }
    return {};
}

/// Stereo white noise, the same every run.
class Noise {
  public:
    void fill(CSAMPLE* pBuffer, SINT samples) {
        for (SINT i = 0; i < samples; ++i) {
            pBuffer[i] = m_distribution(m_generator);
        }
    }

  private:
    std::mt19937 m_generator{12345};
    std::uniform_real_distribution<CSAMPLE> m_distribution{-0.5f, 0.5f};
};

double energy(const CSAMPLE* pBuffer, SINT samples) {
    double sum = 0;
    for (SINT i = 0; i < samples; ++i) {
        sum += pBuffer[i] * pBuffer[i];
    }
    return sum;
}

/// Turns the knobs as the meta knob would: the low pass is down to the left
/// of centre, the high pass up to the right, and the send rises either way.
void setKnob(Parameters* pParameters, double lpf, double hpf, double send) {
    pParameters->value("lpf")->setValue(lpf);
    pParameters->value("hpf")->setValue(hpf);
    pParameters->value("send_amount")->setValue(send);
}

class FilterSendEffectTest : public testing::Test {
  protected:
    FilterSendEffectTest()
            : m_engineParameters(kSampleRate, kFrames),
              m_input(kSamples),
              m_output(kSamples),
              m_expected(kSamples),
              m_filtered(kSamples) {
    }

    const mixxx::EngineParameters m_engineParameters;
    const GroupFeatureState m_features;
    Noise m_noise;
    mixxx::SampleBuffer m_input;
    mixxx::SampleBuffer m_output;
    mixxx::SampleBuffer m_expected;
    mixxx::SampleBuffer m_filtered;
};

} // namespace

TEST_F(FilterSendEffectTest, manifestsLinkTheFilterAndSendToTheMetaKnob) {
    for (const auto& pManifest :
            {FilterEchoEffect::getManifest(), FilterReverbEffect::getManifest()}) {
        SCOPED_TRACE(pManifest->id().toStdString());
        EXPECT_DOUBLE_EQ(0.5, pManifest->metaknobDefault());
        EXPECT_FALSE(pManifest->addDryToWet());
        EXPECT_EQ(EffectManifestParameter::LinkType::LinkedLeft,
                findParameter(pManifest, "lpf")->defaultLinkType());
        EXPECT_EQ(EffectManifestParameter::LinkType::LinkedRight,
                findParameter(pManifest, "hpf")->defaultLinkType());
        const auto pSend = findParameter(pManifest, "send_amount");
        EXPECT_EQ(EffectManifestParameter::LinkType::LinkedLeftRight,
                pSend->defaultLinkType());
        EXPECT_DOUBLE_EQ(0, pSend->getDefault());

        QSet<QString> ids;
        for (int i = 0; i < pManifest->parameters().size(); ++i) {
            const auto& pParameter = pManifest->parameters()[i];
            EXPECT_EQ(i, pParameter->index());
            ids.insert(pParameter->id());
        }
        EXPECT_EQ(pManifest->parameters().size(), ids.size());
    }
    EXPECT_EQ(9, FilterEchoEffect::getManifest()->parameters().size());
    EXPECT_DOUBLE_EQ(1.0,
            findParameter(FilterEchoEffect::getManifest(), "delay_time")
                    ->getDefault());
    EXPECT_EQ(7, FilterReverbEffect::getManifest()->parameters().size());
}

TEST_F(FilterSendEffectTest, filterEchoSoundsLikeTheChain) {
    // The Filter Echo chain: Filter, then Echo, whose input the chain adds
    // back to its output, because Echo is an addDryToWet effect.
    auto filterParameters = newParameters(FilterEffect::getManifest());
    auto echoParameters = newParameters(EchoEffect::getManifest());
    FilterEffect filter;
    EchoEffect echo;
    filter.loadEngineEffectParameters(filterParameters);
    echo.loadEngineEffectParameters(echoParameters);
    FilterGroupState filterState(m_engineParameters);
    EchoGroupState echoState(m_engineParameters);

    auto parameters = newParameters(FilterEchoEffect::getManifest());
    FilterEchoEffect filterEcho;
    filterEcho.loadEngineEffectParameters(parameters);
    FilterEchoGroupState filterEchoState(m_engineParameters);

    // No tempo, so the echo time is in seconds: a quarter second, as the
    // preset's one beat would be at 240 BPM.
    for (auto* pParameters : {&echoParameters, &parameters}) {
        pParameters->value("delay_time")->setValue(0.25);
    }
    echoParameters.value("send_amount")->setValue(0);

    constexpr int kBuffers = 120;
    for (int buffer = 0; buffer < kBuffers; ++buffer) {
        // Centre, then low pass, then back to centre while the echoes play
        // out, then the high pass, then off.
        double lpf = 22050, hpf = 13, send = 0;
        if (buffer >= 10 && buffer < 40) {
            lpf = 600;
            send = 0.8;
        } else if (buffer >= 80) {
            hpf = 2000;
            send = 0.5;
        }
        filterParameters.value("lpf")->setValue(lpf);
        filterParameters.value("hpf")->setValue(hpf);
        echoParameters.value("send_amount")->setValue(send);
        setKnob(&parameters, lpf, hpf, send);

        EffectEnableState enableState = EffectEnableState::Enabled;
        if (buffer == 0) {
            enableState = EffectEnableState::Enabling;
        } else if (buffer == kBuffers - 1) {
            enableState = EffectEnableState::Disabling;
        }

        m_noise.fill(m_input.data(), kSamples);
        filter.processChannel(&filterState,
                m_input.data(),
                m_filtered.data(),
                m_engineParameters,
                enableState,
                m_features);
        echo.processChannel(&echoState,
                m_filtered.data(),
                m_expected.data(),
                m_engineParameters,
                enableState,
                m_features);
        SampleUtil::add(m_expected.data(), m_filtered.data(), kSamples);

        filterEcho.processChannel(&filterEchoState,
                m_input.data(),
                m_output.data(),
                m_engineParameters,
                enableState,
                m_features);

        for (SINT i = 0; i < kSamples; ++i) {
            ASSERT_EQ(m_expected[i], m_output[i]) << "buffer " << buffer << " sample " << i;
        }
    }
}

TEST_F(FilterSendEffectTest, filterEchoKeepsEchoingAfterTheKnobReturns) {
    auto parameters = newParameters(FilterEchoEffect::getManifest());
    FilterEchoEffect filterEcho;
    filterEcho.loadEngineEffectParameters(parameters);
    FilterEchoGroupState state(m_engineParameters);
    parameters.value("delay_time")->setValue(0.25);

    for (int buffer = 0; buffer < 60; ++buffer) {
        const bool turned = buffer < 20;
        setKnob(&parameters, turned ? 600 : 22050, 13, turned ? 1 : 0);
        // Silence once the knob is back, so all that is left is the echo.
        if (buffer < 20) {
            m_noise.fill(m_input.data(), kSamples);
        } else {
            m_input.clear();
        }
        filterEcho.processChannel(&state,
                m_input.data(),
                m_output.data(),
                m_engineParameters,
                buffer == 0 ? EffectEnableState::Enabling : EffectEnableState::Enabled,
                m_features);
        if (buffer == 59) {
            // Still clearly ringing: the echo of the filtered noise.
            EXPECT_GT(energy(m_output.data(), kSamples), 0.1);
        }
    }
}

TEST_F(FilterSendEffectTest, filterReverbAtCentreIsDry) {
    auto parameters = newParameters(FilterReverbEffect::getManifest());
    FilterReverbEffect filterReverb;
    filterReverb.loadEngineEffectParameters(parameters);
    FilterReverbGroupState state(m_engineParameters);

    for (int buffer = 0; buffer < 20; ++buffer) {
        m_noise.fill(m_input.data(), kSamples);
        filterReverb.processChannel(&state,
                m_input.data(),
                m_output.data(),
                m_engineParameters,
                buffer == 0 ? EffectEnableState::Enabling : EffectEnableState::Enabled,
                m_features);
        for (SINT i = 0; i < kSamples; ++i) {
            ASSERT_NEAR(m_input[i], m_output[i], 1e-6) << "buffer " << buffer;
        }
    }
}

TEST_F(FilterSendEffectTest, filterReverbFiltersAndKeepsItsTail) {
    auto parameters = newParameters(FilterReverbEffect::getManifest());
    FilterReverbEffect filterReverb;
    filterReverb.loadEngineEffectParameters(parameters);
    FilterReverbGroupState state(m_engineParameters);

    // The low pass with a full send for a while.
    setKnob(&parameters, 600, 13, 1);
    double inputEnergy = 0;
    double outputEnergy = 0;
    for (int buffer = 0; buffer < 40; ++buffer) {
        m_noise.fill(m_input.data(), kSamples);
        filterReverb.processChannel(&state,
                m_input.data(),
                m_output.data(),
                m_engineParameters,
                buffer == 0 ? EffectEnableState::Enabling : EffectEnableState::Enabled,
                m_features);
        if (buffer >= 20) {
            inputEnergy += energy(m_input.data(), kSamples);
            outputEnergy += energy(m_output.data(), kSamples);
        }
    }
    // White noise loses most of its energy to a 600 Hz low pass, even with
    // the reverb added.
    EXPECT_LT(outputEnergy, inputEnergy / 4);

    // Back to centre, then silence: the reverb still rings.
    setKnob(&parameters, 22050, 13, 0);
    m_input.clear();
    for (int buffer = 0; buffer < 10; ++buffer) {
        filterReverb.processChannel(&state,
                m_input.data(),
                m_output.data(),
                m_engineParameters,
                EffectEnableState::Enabled,
                m_features);
    }
    EXPECT_GT(energy(m_output.data(), kSamples), 1e-3);

    // Switching off ramps the output down to silence.
    filterReverb.processChannel(&state,
            m_input.data(),
            m_output.data(),
            m_engineParameters,
            EffectEnableState::Disabling,
            m_features);
    EXPECT_NEAR(0, m_output[kSamples - 1], 1e-6);
    EXPECT_NEAR(0, m_output[kSamples - 2], 1e-6);
}
