#pragma once

#include <array>
#include <algorithm>
#include <cstdint>
#include <opus.h>

class HeadphoneOpus {
    OpusEncoder* encoder = nullptr;
    static constexpr int framesPerPacket = 1920;  // 40 ms at 48 kHz
    std::array<int16_t, framesPerPacket * 2> pcm{};
    unsigned filled = 0, payload = 0;
    uint16_t sequence = 0;

public:
    ~HeadphoneOpus() { stop(); }
    void stop() {
        if (encoder) opus_encoder_destroy(encoder);
        encoder = nullptr;
        filled = 0;
    }
    void start(unsigned kbps) {
        if (encoder) {
            if (opus_encoder_ctl(encoder, OPUS_SET_BITRATE(static_cast<int>(kbps * 1000))) != OPUS_OK)
                throw E_FAIL;
            payload = kbps * 5;
            return;
        }
        int error;
        encoder = opus_encoder_create(48000, 2, OPUS_APPLICATION_AUDIO, &error);
        if (!encoder || error != OPUS_OK ||
            opus_encoder_ctl(encoder, OPUS_SET_BITRATE(static_cast<int>(kbps * 1000))) != OPUS_OK ||
            opus_encoder_ctl(encoder, OPUS_SET_VBR(0)) != OPUS_OK ||
            opus_encoder_ctl(encoder, OPUS_SET_SIGNAL(OPUS_SIGNAL_MUSIC)) != OPUS_OK ||
            opus_encoder_ctl(encoder, OPUS_SET_FORCE_CHANNELS(2)) != OPUS_OK)
            throw E_FAIL;
        payload = kbps * 5;
        sequence = 0;
    }
    template<class Emit> void encode(const int16_t* samples, unsigned frames, bool silent, Emit emit) {
        while (frames) {
            unsigned take = std::min<unsigned>(frames, framesPerPacket - filled);
            auto out = pcm.begin() + 2 * filled;
            if (silent) std::fill_n(out, 2 * take, 0);
            else {
                std::copy_n(samples, 2 * take, out);
                samples += 2 * take;
            }
            filled += take;
            frames -= take;
            if (filled == framesPerPacket) {
                std::array<BYTE,291> block{};
                block[0] = static_cast<BYTE>(sequence);
                block[1] = static_cast<BYTE>(sequence++ >> 8);
                block[2] = payload == 240 ? 0xfc : 0xfb;
                int bytes = opus_encode(encoder, pcm.data(), framesPerPacket, block.data() + 3, payload);
                if (bytes != static_cast<int>(payload)) throw E_FAIL;
                emit(block);
                filled = 0;
            }
        }
    }
};
