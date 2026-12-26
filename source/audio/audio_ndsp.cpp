#include "audio_ndsp.hpp"

#include <cstring>

namespace zp {

namespace {

// Paso 16.16: (7575.7576 / 24858.0) * 65536 = 19972
constexpr uint32_t kOkiResampleStep = 19972U;

inline int16_t clampS16(int32_t v) {
    if (v > 32767)  return 32767;
    if (v < -32768) return -32768;
    return static_cast<int16_t>(v);
}

} // namespace

bool AudioNdsp::init() {
    m_oki.init("romfs:/snd/oki_rom.bin");
    m_opl.reset();
    m_cmdHead.store(0, std::memory_order_relaxed);
    m_cmdTail.store(0, std::memory_order_relaxed);
    m_okiPhase = 0;
    m_okiPrev  = 0;
    m_okiCurr  = 0;

    // Inicializar ndsp; si falta dspfirm.cdc en consola real, continuar en modo silencioso seguro
    if (R_FAILED(ndspInit())) {
        m_dspReady = false;
        return true;
    }

    ndspSetOutputMode(NDSP_OUTPUT_STEREO);
    ndspSetClippingMode(NDSP_CLIP_SOFT);
    ndspChnReset(0);
    ndspChnSetInterp(0, NDSP_INTERP_POLYPHASE);
    ndspChnSetRate(0, static_cast<float>(kSampleRate));
    ndspChnSetFormat(0, NDSP_FORMAT_STEREO_PCM16);

    float mix[12]{};
    mix[0] = 1.0f;
    mix[1] = 1.0f;
    ndspChnSetMix(0, mix);

    const size_t totalBytes = static_cast<size_t>(kNumBuffers) * kBufferFrames * 2U * sizeof(int16_t);
    m_pcmPool = static_cast<int16_t*>(linearAlloc(totalBytes));
    if (!m_pcmPool) {
        ndspExit();
        m_dspReady = false;
        return true;
    }
    std::memset(m_pcmPool, 0, totalBytes);
    DSP_FlushDataCache(m_pcmPool, totalBytes);

    for (uint32_t i = 0; i < kNumBuffers; ++i) {
        std::memset(&m_waveBufs[i], 0, sizeof(ndspWaveBuf));
        m_waveBufs[i].data_pcm16 = m_pcmPool + (i * kBufferFrames * 2U);
        m_waveBufs[i].nsamples   = kBufferFrames;
        m_waveBufs[i].status     = NDSP_WBUF_FREE;
    }

    LightEvent_Init(&m_audioEvent, RESET_ONESHOT);
    ndspSetCallback(ndspCallback, this);

    // Permitir hilo de audio dedicado en Core 1 (o Core 2 en N3DS, o fallback Core 0)
    APT_SetAppCpuTimeLimit(30);
    s32 mainPrio = 0x30;
    svcGetThreadPriority(&mainPrio, CUR_THREAD_HANDLE);
    s32 audioPrio = (mainPrio > 0x19) ? (mainPrio - 1) : 0x18;

    m_running.store(true, std::memory_order_release);
    m_thread = threadCreate(audioThreadEntry, this, 32U * 1024U, audioPrio, 1, false);
    if (!m_thread) {
        m_thread = threadCreate(audioThreadEntry, this, 32U * 1024U, audioPrio, 2, false);
    }
    if (!m_thread) {
        m_thread = threadCreate(audioThreadEntry, this, 32U * 1024U, audioPrio, 0, false);
    }

    if (!m_thread) {
        m_running.store(false, std::memory_order_release);
        ndspSetCallback(nullptr, nullptr);
        linearFree(m_pcmPool);
        m_pcmPool = nullptr;
        ndspExit();
        m_dspReady = false;
        return true;
    }

    m_dspReady = true;
    LightEvent_Signal(&m_audioEvent);
    return true;
}

void AudioNdsp::shutdown() {
    if (!m_dspReady) {
        return;
    }

    m_running.store(false, std::memory_order_release);
    LightEvent_Signal(&m_audioEvent);

    if (m_thread) {
        threadJoin(m_thread, U64_MAX);
        threadFree(m_thread);
        m_thread = nullptr;
    }

    ndspSetCallback(nullptr, nullptr);
    ndspChnWaveBufClear(0);
    ndspChnReset(0);

    if (m_pcmPool) {
        linearFree(m_pcmPool);
        m_pcmPool = nullptr;
    }

    ndspExit();
    m_dspReady = false;
}

void AudioNdsp::enqueueCmd(CmdType type, uint8_t value) {
    if (!m_dspReady) {
        return;
    }
    const uint32_t head = m_cmdHead.load(std::memory_order_relaxed);
    const uint32_t next = (head + 1U) & (kCmdQueueSize - 1U);
    if (next != m_cmdTail.load(std::memory_order_acquire)) {
        m_cmdQueue[head] = AudioCmd{ type, value };
        m_cmdHead.store(next, std::memory_order_release);
    }
}

void AudioNdsp::writeOkiCommand(uint8_t data) {
    m_oki.onCore0WriteCommand(data);
    enqueueCmd(CmdType::OkiCmd, data);
}

void AudioNdsp::writeOkiBank(uint8_t bank) {
    enqueueCmd(CmdType::OkiBank, bank & 1U);
}

void AudioNdsp::writeOplAddress(uint8_t addr) {
    m_opl.onCore0WriteAddress(addr);
    enqueueCmd(CmdType::OplAddr, addr);
}

void AudioNdsp::writeOplData(uint8_t data) {
    m_opl.onCore0WriteData(data);
    enqueueCmd(CmdType::OplData, data);
}

void AudioNdsp::drainCommands() {
    uint32_t tail = m_cmdTail.load(std::memory_order_relaxed);
    const uint32_t head = m_cmdHead.load(std::memory_order_acquire);
    while (tail != head) {
        const AudioCmd cmd = m_cmdQueue[tail];
        tail = (tail + 1U) & (kCmdQueueSize - 1U);
        switch (cmd.type) {
            case CmdType::OplAddr:
                m_opl.applyAddressOnAudioThread(cmd.value);
                break;
            case CmdType::OplData:
                m_opl.applyDataOnAudioThread(cmd.value);
                break;
            case CmdType::OkiCmd:
                m_oki.applyCommandOnAudioThread(cmd.value);
                break;
            case CmdType::OkiBank:
                m_oki.applyBankOnAudioThread(cmd.value);
                break;
        }
    }
    m_cmdTail.store(tail, std::memory_order_release);
}

void AudioNdsp::fillBuffer(int16_t* dstStereo, uint32_t frames) {
    constexpr uint32_t kSubBlock = 64;
    uint32_t done = 0;

    while (done < frames) {
        drainCommands();
        const uint32_t count = ((frames - done) < kSubBlock) ? (frames - done) : kSubBlock;
        for (uint32_t i = 0; i < count; ++i) {
            // YM3812 OPL2 (ganancia ~0.55 matching unico.cpp 0.40/0.80 balance)
            const int32_t fm = (m_opl.generateSample24858() * 140) >> 8;

            // OKI6295 remuestreado 7575.76 Hz -> 24858 Hz con interpolación lineal 16.16
            m_okiPhase += kOkiResampleStep;
            while (m_okiPhase >= 65536U) {
                m_okiPhase -= 65536U;
                m_okiPrev = m_okiCurr;
                m_okiCurr = m_oki.clockSample();
            }
            const int32_t frac = static_cast<int32_t>(m_okiPhase >> 8U); // 0..255
            const int32_t okiInterp = m_okiPrev + (((m_okiCurr - m_okiPrev) * frac) >> 8);
            const int32_t oki = (okiInterp * 220) >> 8;

            const int16_t sample = clampS16(fm + oki);
            const uint32_t idx = (done + i) * 2U;
            dstStereo[idx + 0U] = sample;
            dstStereo[idx + 1U] = sample;
        }
        done += count;
    }
}

void AudioNdsp::ndspCallback(void* userData) {
    auto* self = static_cast<AudioNdsp*>(userData);
    if (self && self->m_running.load(std::memory_order_relaxed)) {
        LightEvent_Signal(&self->m_audioEvent);
    }
}

void AudioNdsp::audioThreadEntry(void* arg) {
    auto* self = static_cast<AudioNdsp*>(arg);
    if (self) {
        self->audioThreadLoop();
    }
    threadExit(0);
}

void AudioNdsp::audioThreadLoop() {
    constexpr size_t kBufBytes = kBufferFrames * 2U * sizeof(int16_t);
    while (m_running.load(std::memory_order_acquire)) {
        bool queuedAny = false;
        for (uint32_t i = 0; i < kNumBuffers; ++i) {
            ndspWaveBuf& wb = m_waveBufs[i];
            if (wb.status == NDSP_WBUF_FREE || wb.status == NDSP_WBUF_DONE) {
                fillBuffer(wb.data_pcm16, kBufferFrames);
                DSP_FlushDataCache(wb.data_pcm16, kBufBytes);
                wb.status = NDSP_WBUF_FREE;
                ndspChnWaveBufAdd(0, &wb);
                queuedAny = true;
            }
        }
        if (!queuedAny) {
            LightEvent_WaitTimeout(&m_audioEvent, 25000000ULL); // 25 ms máx para respuesta rápida al salir
        }
    }
}

} // namespace zp
