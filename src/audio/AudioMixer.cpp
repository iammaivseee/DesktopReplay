#include "audio/AudioMixer.hpp"

extern "C" {
#include <libavutil/channel_layout.h>
#include <libavutil/samplefmt.h>
#include <libswresample/swresample.h>
}
#include <algorithm>
#include <cmath>
#if defined(_M_X64) || defined(__SSE2__)
#include <emmintrin.h>
#endif

namespace dr {

// Remove non-finite device samples before the voice filters and AAC encoder.
// An all-ones exponent denotes either infinity or NaN. Leave every finite bit intact.
static void sanitize(std::vector<float>& samples)
{
    size_t i = 0;
#if defined(_M_X64) || defined(__SSE2__)
    const auto exponent = _mm_set1_epi32(0x7f800000);
    for (; i + 4 <= samples.size(); i += 4) {
        const auto values = _mm_loadu_ps(samples.data()+i);
        const auto bad = _mm_cmpeq_epi32(_mm_and_si128(_mm_castps_si128(values),exponent),exponent);
        _mm_storeu_ps(samples.data()+i, _mm_andnot_ps(_mm_castsi128_ps(bad),values));
    }
#endif
    for (; i < samples.size(); ++i)
        if (!std::isfinite(samples[i])) samples[i] = 0.0f;
}

AudioMixer::AudioMixer(int sampleRate, int channels) : m_rate(sampleRate), m_channels(channels) {}
AudioMixer::~AudioMixer()
{
    for (auto& input : m_inputs) swr_free(&input.resampler);
}

bool AudioMixer::push(int source, const float* samples, int frames, int channels, int sampleRate,
                      int64_t startPts, float gain)
{
    if (source < 0 || source >= int(m_inputs.size()) || !samples || frames <= 0 || channels <= 0
        || sampleRate <= 0 || frames > sampleRate * 2) return false;
    std::lock_guard lock(m_mutex);
    auto& input = m_inputs[source];
    // Missing samples already read as silence. Never feed muted speech into
    // the resampling filter: its delay would leak into the next open block.
    if (gain == 0.0f) {
        input.anchored = false;
        return true;
    }
    // WASAPI commonly delivers exactly the interleaved float format we store.
    // In that case there is no rate conversion, delay or channel remapping.
    const bool direct = channels == m_channels && sampleRate == m_rate;
    if (input.rate != sampleRate || input.channels != channels || (!direct && !input.resampler)) {
        swr_free(&input.resampler);
        if (!direct) {
            AVChannelLayout inLayout{}, outLayout{};
            av_channel_layout_default(&inLayout, channels);
            av_channel_layout_default(&outLayout, m_channels);
            const int result = swr_alloc_set_opts2(&input.resampler, &outLayout, AV_SAMPLE_FMT_FLT,
                m_rate, &inLayout, AV_SAMPLE_FMT_FLT, sampleRate, 0, nullptr);
            av_channel_layout_uninit(&inLayout);
            av_channel_layout_uninit(&outLayout);
            if (result < 0 || swr_init(input.resampler) < 0) {
                swr_free(&input.resampler);
                return false;
            }
        }
        input.rate = sampleRate;
        input.channels = channels;
        input.anchored = false;
    }
    // Preserve sample continuity through timestamp jitter; real gaps/discontinuities
    // re-anchor instead of concatenating unrelated moments in the recording.
    if (!input.anchored || std::abs(startPts - input.nextPts) > m_rate / 20) {
        input.nextPts = startPts;
        input.anchored = true;
        if (!direct) {
            swr_close(input.resampler);
            if (swr_init(input.resampler) < 0) return false;
        }
    }
    const int capacity = direct ? frames : swr_get_out_samples(input.resampler, frames);
    if (capacity <= 0) return false;
    Block block{input.nextPts, {}};
    if (!input.spare.empty()) {
        block.samples = std::move(input.spare.back());
        input.spare.pop_back();
    }
    int count = frames;
    if (direct) {
        block.samples.assign(samples, samples + size_t(frames) * m_channels);
    } else {
        block.samples.resize(static_cast<size_t>(capacity) * m_channels);
        uint8_t* output = reinterpret_cast<uint8_t*>(block.samples.data());
        const uint8_t* data = reinterpret_cast<const uint8_t*>(samples);
        count = swr_convert(input.resampler, &output, capacity, &data, frames);
        if (count < 0) return false;
        block.samples.resize(static_cast<size_t>(count) * m_channels);
    }
    input.nextPts += count;
    if (gain != 1.0f) for (float& sample : block.samples) sample *= gain;
    if (input.nextPts > m_readUntil && count > 0) {
        input.queued += block.samples.size();
        input.blocks.push_back(std::move(block));
    }
    while (input.queued > static_cast<size_t>(m_rate) * m_channels * 2 && !input.blocks.empty()) {
        input.queued -= input.blocks.front().samples.size();
        input.blocks.pop_front();
    }
    return true;
}

std::vector<float> AudioMixer::read(int64_t startPts, int frames)
{
    auto tracks = readSeparate(startPts, frames);
    mixIntoPrimary(tracks);
    return std::move(tracks[0]);
}

void AudioMixer::mixIntoPrimary(Tracks& tracks)
{
    for (size_t i = 0; i < tracks[0].size(); ++i)
        tracks[0][i] = std::clamp(tracks[0][i] + tracks[1][i], -1.0f, 1.0f);
}

AudioMixer::Tracks AudioMixer::readSeparate(int64_t startPts, int frames)
{
    Tracks output;
    readSeparate(startPts, frames, output);
    return output;
}

void AudioMixer::readSeparate(int64_t startPts, int frames, Tracks& output)
{
    for (int i = 0; i < 2; ++i) output[i].assign(static_cast<size_t>(std::max(0, frames)) * m_channels, 0.0f);
    if (frames <= 0) return;
    std::unique_lock lock(m_mutex);
    const int64_t end = startPts + frames;
    for (size_t source = 0; source < m_inputs.size(); ++source) {
        auto& input = m_inputs[source];
        if (source == 2) {
            if (!input.anchored) { output[2].clear(); continue; }
            output[2].assign(static_cast<size_t>(frames) * m_channels, 0.0f);
        }
        for (const auto& block : input.blocks) {
            const int64_t first = std::max(startPts, block.pts);
            const int64_t last = std::min(end, block.pts + static_cast<int64_t>(block.samples.size() / m_channels));
            if (last <= first) continue;
            const auto* src = block.samples.data() + (first - block.pts) * m_channels;
            auto* dst = output[source].data() + (first - startPts) * m_channels;
            // Keep overlapping/discontinuous blocks additive, including partial reads.
            const auto n = size_t(last - first) * m_channels;
            for (size_t i = 0; i < n; ++i) dst[i] += src[i];
        }
        while (!input.blocks.empty() && input.blocks.front().pts
               + static_cast<int64_t>(input.blocks.front().samples.size() / m_channels) <= end) {
            input.queued -= input.blocks.front().samples.size();
            // Recycle normal WASAPI blocks only, never hold on to a large discontinuity.
            if (input.spare.size() < 16 && input.blocks.front().samples.capacity() <= 8192)
                input.spare.emplace_back(std::move(input.blocks.front().samples));
            input.blocks.pop_front();
        }
    }
    m_readUntil = end;
    lock.unlock();
    for (auto& track : output) sanitize(track);
}

} // namespace dr
