#pragma once

#include <cmath>
#include <cstdint>
#include <memory>
#include <vector>
#include <QCoreApplication>
#include "audio/stream.h"
#include "generator/generator.h"
#include "generator/generatorthread.h"
#include "meta/metainput.h"
#include "source/inputsource.h"
#include "source/sourcelist.h"

// Synthetic input and generator fixtures shared by the tests that drive the Auto Shot automation
// and the calibration assistants. Nothing here opens a physical audio device.
class AutoShotTestSupport
{
public:
    static Generator &generator(std::shared_ptr<Generator> &holder)
    {
        if (!holder)
            holder = std::make_shared<Generator>(nullptr);
        auto &generator = *holder;
        // Never open a physical output: an unknown device fails silently once deviceError is detached.
        QObject::disconnect(&generator.m_thread, &GeneratorThread::deviceError, &generator, nullptr);
        generator.m_thread.m_deviceId = QStringLiteral("autoshot-test-no-device");
        generator.m_thread.m_channels = {0};
        auto *shot = generator.autoShot();
        shot->stop();
        shot->m_listenMs = 0;
        shot->m_noiseFloorStartMs = 0;
        shot->m_settleMs = 0;
        shot->m_noiseTailMs = 0;
        shot->m_levelSettleMs = 1000;
        shot->m_rampDbPerSecond = 1e6;
        shot->m_useRecommended = false;
        shot->m_hasSessionLevel = true;
        shot->m_sessionLevel = -24;
        return generator;
    }

    static std::shared_ptr<InputSource> source(SourceList &list, audio::Stream &stream,
                                               Meta::Input::Mode mode = Meta::Input::FFT10)
    {
        auto source = std::make_shared<InputSource>(nullptr, false);
        source->m_timerThread.quit();
        source->m_timerThread.wait(3000);
        source->setMode(mode);
        source->setAverageType(Meta::Input::Off);
        // Short synthetic input settles within one second with the moving average.
        source->setLevelResponse(Meter::RollingWindow);
        source->Abstract::Source::setActive(true);
        source->attachAudioStream(stream);
        list.appendItem(Shared::Source(source));
        list.setSelected(list.count() - 1);
        return source;
    }

    // Writes 2048-frame blocks; the reference is uncorrelated-free noise and the microphone a scaled copy.
    static void feed(InputSource &source, int blocks, float amplitude = 0.1f, float micScale = 1.f,
                     bool sine = false)
    {
        static std::uint32_t seed = 1;
        std::vector<float> signal(4096);
        for (int block = 0; block < blocks; ++block) {
            for (std::size_t i = 0; i < signal.size() / 2; ++i) {
                float value;
                if (sine) {
                    value = float(std::sin((block * (signal.size() / 2) + i) *
                        2 * std::acos(-1.0) * 1000 / 48000));
                } else {
                    seed = seed * 1664525u + 1013904223u;
                    value = float(seed >> 8) / float(1u << 24) * 2.f - 1.f;
                }
                signal[i * 2] = micScale * amplitude * value;
                signal[i * 2 + 1] = amplitude * value;
            }
            source.writeData(reinterpret_cast<const char *>(signal.data()), qint64(signal.size() * sizeof(float)));
            source.transform();
            QCoreApplication::processEvents();
        }
    }
};
