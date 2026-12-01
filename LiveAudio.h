#pragma once
#include <algorithm>
#include <array>
#include <cstdint>

// 10 ms of 24 kHz stereo IMA ADPCM. Each channel starts with its literal
// first sample and a step index, so dropped unsent blocks need no reset.
namespace apc2 {
constexpr unsigned rate = 24000;
constexpr unsigned frames = rate / 100;
using Block = std::array<uint8_t, 6 + frames - 1>;
constexpr int steps[] = {
    7,8,9,10,11,12,13,14,16,17,19,21,23,25,28,31,34,37,41,45,50,55,
    60,66,73,80,88,97,107,118,130,143,157,173,190,209,230,253,279,307,
    337,371,408,449,494,544,598,658,724,796,876,963,1060,1166,1282,1411,
    1552,1707,1878,2066,2272,2499,2749,3024,3327,3660,4026,4428,4871,
    5358,5894,6484,7132,7845,8630,9493,10442,11487,12635,13899,15289,
    16818,18500,20350,22385,24623,27086,29794,32767
};
constexpr int indexChange[] = {-1,-1,-1,-1,2,4,6,8};

struct Channel {
    int predictor = 0;
    int index = 0;
    uint8_t encode(int sample) {
        int diff = sample - predictor;
        const int sign = diff < 0 ? 8 : 0;
        if (diff < 0) diff = -diff;
        int step = steps[index], delta = step >> 3, code = 0;
        for (int bit = 4; bit != 0; bit >>= 1, step >>= 1) {
            if (diff >= step) { code |= bit; diff -= step; delta += step; }
        }
        predictor = std::clamp(predictor + (sign ? -delta : delta), -32768, 32767);
        index = std::clamp(index + indexChange[code], 0, 88);
        return static_cast<uint8_t>(sign | code);
    }
};

class Encoder {
    Channel channels[2];
    unsigned count = 0;
public:
    Block block{};
    void discardPartial() { count = 0; }
    bool append(int16_t left, int16_t right) {
        if (count == 0) {
            channels[0].predictor = left;
            channels[1].predictor = right;
            for (unsigned ch = 0; ch < 2; ++ch) {
                const auto sample = static_cast<uint16_t>(channels[ch].predictor);
                block[ch * 3] = static_cast<uint8_t>(sample);
                block[ch * 3 + 1] = static_cast<uint8_t>(sample >> 8);
                block[ch * 3 + 2] = static_cast<uint8_t>(channels[ch].index);
            }
        } else {
            block[5 + count] = static_cast<uint8_t>((channels[0].encode(left) << 4) | channels[1].encode(right));
        }
        if (++count != frames) return false;
        count = 0;
        return true;
    }
};
// APC3 headphone packets carry 40 ms in the same 245-byte wire envelope.
// Decimate the 24 kHz mix with a 15-tap half-band filter before ADPCM.
class HeadphoneEncoder {
    Channel channel;
    std::array<int,15> history{};
    unsigned pos = 0, phase = 0, count = 0;
public:
    Block block{};
    void reset() { *this = HeadphoneEncoder{}; }
    bool append(int16_t left, int16_t right) {
        history[pos] = (static_cast<int>(left) + right) / 2;
        pos = (pos + 1) % history.size();
        phase ^= 1;
        if (phase) return false;
        constexpr int taps[] = {-58,0,307,0,-1183,0,5030,8192,5030,0,-1183,0,307,0,-58};
        int sum = 0;
        for (unsigned i = 0; i < history.size(); ++i) sum += taps[i] * history[(pos + i) % history.size()];
        int sample = std::clamp(sum / 16384, -32768, 32767);
        if (count == 0) {
            channel.predictor = sample;
            block[0] = static_cast<uint8_t>(sample);
            block[1] = static_cast<uint8_t>(static_cast<uint16_t>(sample) >> 8);
            block[2] = 0xff;
            block[3] = static_cast<uint8_t>(channel.index);
            block[4] = 0;
        } else {
            uint8_t code = channel.encode(sample);
            auto& octet = block[5 + (count - 1) / 2];
            if (count & 1) octet = static_cast<uint8_t>(code << 4);
            else octet |= code;
        }
        if (++count != 480) return false;
        count = 0;
        return true;
    }
};

}
