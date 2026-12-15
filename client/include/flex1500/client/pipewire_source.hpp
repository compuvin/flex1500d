// SPDX-License-Identifier: GPL-3.0-only

#ifndef FLEX1500_CLIENT_PIPEWIRE_SOURCE_HPP
#define FLEX1500_CLIENT_PIPEWIRE_SOURCE_HPP

#include "flex1500/client/audio_ring.hpp"

#include <atomic>
#include <thread>

#include <pipewire/stream.h>

struct pw_main_loop;
struct spa_io_rate_match;

namespace flex1500::client {

class PipeWireSource {
public:
    PipeWireSource(AudioRing &audio, std::size_t target_frames,
                   std::size_t latency_threshold_frames);
    ~PipeWireSource();
    PipeWireSource(const PipeWireSource &) = delete;
    PipeWireSource &operator=(const PipeWireSource &) = delete;

    void start();
    void stop();
    void set_latency_threshold(std::size_t frames)
    {
        latency_threshold_frames_.store(frames, std::memory_order_relaxed);
    }
    std::int32_t correction_ppm() const { return correction_ppm_.load(); }
    std::uint64_t requested_frames() const { return requested_frames_.load(); }
    std::uint64_t supplied_frames() const { return supplied_frames_.load(); }
    std::uint64_t resync_events() const { return resync_events_.load(); }
    std::uint64_t resync_discarded() const
    {
        return resync_discarded_.load();
    }

private:
    static void process(void *data);
    static void state_changed(void *data, pw_stream_state old_state,
                              pw_stream_state state, const char *error);

    AudioRing &audio_;
    std::atomic<spa_io_rate_match *> rate_match_{nullptr};
    std::atomic<std::int32_t> correction_ppm_{0};
    std::atomic<std::uint64_t> requested_frames_{0};
    std::atomic<std::uint64_t> supplied_frames_{0};
    double smoothed_depth_ = 0.0;
    bool depth_initialized_ = false;
    std::size_t previous_latency_threshold_frames_ = 0;
    const std::size_t target_frames_;
    std::atomic<std::size_t> latency_threshold_frames_;
    std::atomic<std::uint64_t> resync_events_{0};
    std::atomic<std::uint64_t> resync_discarded_{0};
    pw_main_loop *loop_ = nullptr;
    pw_stream *stream_ = nullptr;
    std::thread thread_;
    std::atomic_bool ready_{false};
};

} // namespace flex1500::client

#endif
