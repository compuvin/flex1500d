// SPDX-License-Identifier: GPL-3.0-only

#include "flex1500/client/pipewire_source.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <cstdio>
#include <stdexcept>

#include <pipewire/pipewire.h>
#include <spa/param/audio/format-utils.h>
#include <spa/node/io.h>

namespace flex1500::client {

PipeWireSource::PipeWireSource(
    AudioRing &audio, std::size_t target_frames,
    std::size_t latency_threshold_frames)
    : audio_(audio),
      target_frames_(target_frames),
      latency_threshold_frames_(latency_threshold_frames)
{
}

PipeWireSource::~PipeWireSource()
{
    stop();
}

void PipeWireSource::process(void *data)
{
    auto *source = static_cast<PipeWireSource *>(data);
    pw_buffer *pw_buffer = pw_stream_dequeue_buffer(source->stream_);
    if (pw_buffer == nullptr) return;
    spa_buffer *buffer = pw_buffer->buffer;
    spa_data &plane = buffer->datas[0];
    if (plane.data == nullptr || plane.chunk == nullptr) {
        pw_stream_queue_buffer(source->stream_, pw_buffer);
        return;
    }
    auto *output = static_cast<float *>(plane.data);
    const std::size_t capacity = plane.maxsize / sizeof(float);
    const std::size_t requested = pw_buffer->requested > 0
        ? std::min<std::size_t>(pw_buffer->requested, capacity) : capacity;

    const std::size_t queued = source->audio_.available();
    const auto threshold =
        source->latency_threshold_frames_.load(std::memory_order_relaxed);
    const bool widened =
        threshold > source->previous_latency_threshold_frames_;
    source->previous_latency_threshold_frames_ = threshold;
    if (queued > threshold) {
        const std::size_t discarded =
            source->audio_.discard_oldest(queued - source->target_frames_);
        if (discarded > 0) {
            source->resync_discarded_.fetch_add(
                discarded, std::memory_order_relaxed);
            source->resync_events_.fetch_add(1, std::memory_order_release);
        }
    }

    const double depth_before_read =
        static_cast<double>(source->audio_.available());
    const std::size_t produced = source->audio_.pop(output, requested);
    std::int32_t correction_ppm = 0;
    if (auto *match = source->rate_match_.load(std::memory_order_acquire)) {
        if (!source->depth_initialized_ || produced < requested) {
            source->smoothed_depth_ = source->target_frames_;
            source->depth_initialized_ = true;
        } else if (widened) {
            source->smoothed_depth_ = depth_before_read;
        } else {
            // Roughly two seconds of smoothing at 48 kHz.
            const double weight = std::min(1.0, requested / 96000.0);
            source->smoothed_depth_ +=
                weight * (depth_before_read - source->smoothed_depth_);
        }
        const double error = source->smoothed_depth_ - source->target_frames_;
        match->rate = 1.0 - std::clamp(error / 2400000.0, -0.002, 0.002);
        match->flags |= SPA_IO_RATE_MATCH_FLAG_ACTIVE;
        correction_ppm = static_cast<std::int32_t>(
            std::lround((match->rate - 1.0) * 1000000.0));
    }
    source->correction_ppm_.store(correction_ppm, std::memory_order_relaxed);
    source->supplied_frames_.fetch_add(produced, std::memory_order_relaxed);
    source->requested_frames_.fetch_add(pw_buffer->requested,
                                        std::memory_order_release);
    std::fill(output + produced, output + requested, 0.0f);
    plane.chunk->offset = 0;
    plane.chunk->stride = sizeof(float);
    plane.chunk->size = requested * sizeof(float);
    pw_stream_queue_buffer(source->stream_, pw_buffer);
}

void PipeWireSource::state_changed(void *data, pw_stream_state,
                                   pw_stream_state state, const char *)
{
    auto *source = static_cast<PipeWireSource *>(data);
    if (state == PW_STREAM_STATE_PAUSED || state == PW_STREAM_STATE_STREAMING)
        source->ready_.store(true);
}

void PipeWireSource::start()
{
    if (loop_ != nullptr) return;
    pw_init(nullptr, nullptr);
    loop_ = pw_main_loop_new(nullptr);
    if (loop_ == nullptr) throw std::runtime_error("create PipeWire loop failed");

    static const pw_stream_events events = [] {
        pw_stream_events value{};
        value.version = PW_VERSION_STREAM_EVENTS;
        value.state_changed = state_changed;
        value.io_changed = [](void *data, std::uint32_t id, void *area,
                              std::uint32_t size) {
            if (id != SPA_IO_RateMatch) return;
            auto *source = static_cast<PipeWireSource *>(data);
            auto *match = size >= sizeof(spa_io_rate_match)
                ? static_cast<spa_io_rate_match *>(area) : nullptr;
            source->rate_match_.store(match, std::memory_order_release);
            std::fprintf(stderr, "[audio] PipeWire RX rate-match area: %s\n",
                         match ? "available" : "unavailable");
        };
        value.process = process;
        return value;
    }();
    stream_ = pw_stream_new_simple(
        pw_main_loop_get_loop(loop_), "FLEX-1500 RX",
        pw_properties_new(PW_KEY_MEDIA_TYPE, "Audio",
                          PW_KEY_MEDIA_CATEGORY, "Playback",
                          PW_KEY_MEDIA_CLASS, "Audio/Source",
                          PW_KEY_NODE_NAME, "flex1500-client-rx",
                          PW_KEY_NODE_DESCRIPTION, "FLEX-1500 RX", nullptr),
        &events, this);
    if (stream_ == nullptr) throw std::runtime_error("create PipeWire source failed");

    std::uint8_t storage[1024];
    spa_pod_builder builder = SPA_POD_BUILDER_INIT(storage, sizeof(storage));
    spa_audio_info_raw format{};
    format.format = SPA_AUDIO_FORMAT_F32;
    format.rate = 48000;
    format.channels = 1;
    format.position[0] = SPA_AUDIO_CHANNEL_MONO;
    const spa_pod *parameters[] = {
        spa_format_audio_raw_build(&builder, SPA_PARAM_EnumFormat, &format),
    };
    const int result = pw_stream_connect(
        stream_, PW_DIRECTION_OUTPUT, PW_ID_ANY,
        static_cast<pw_stream_flags>(PW_STREAM_FLAG_MAP_BUFFERS |
                                     PW_STREAM_FLAG_RT_PROCESS),
        parameters, 1);
    if (result < 0) throw std::runtime_error("connect PipeWire source failed");
    thread_ = std::thread([this] { pw_main_loop_run(loop_); });
}

void PipeWireSource::stop()
{
    if (loop_ == nullptr) return;
    pw_main_loop_quit(loop_);
    if (thread_.joinable()) thread_.join();
    if (stream_ != nullptr) pw_stream_destroy(stream_);
    pw_main_loop_destroy(loop_);
    stream_ = nullptr;
    loop_ = nullptr;
    ready_.store(false);
    pw_deinit();
}

} // namespace flex1500::client
