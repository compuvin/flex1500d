// SPDX-License-Identifier: GPL-3.0-only

#include "flex1500/client/audio_ring.hpp"

#include <array>
#include <cstdlib>

int main()
{
    flex1500::client::AudioRing ring(4);
    const std::array<float, 3> first = {1.0f, 2.0f, 3.0f};
    std::array<float, 4> output{};

    if (ring.push(first.data(), first.size()) != first.size()) return EXIT_FAILURE;
    if (ring.available() != first.size()) return EXIT_FAILURE;

    ring.set_accepting(false);
    const float rejected = 4.0f;
    if (ring.push(&rejected, 1) != 0) return EXIT_FAILURE;
    if (ring.available() != first.size()) return EXIT_FAILURE;

    if (ring.pop(output.data(), output.size()) != first.size()) return EXIT_FAILURE;
    if (output[0] != 1.0f || output[1] != 2.0f || output[2] != 3.0f)
        return EXIT_FAILURE;
    if (ring.available() != 0) return EXIT_FAILURE;

    ring.set_accepting(true);
    if (ring.push(&rejected, 1) != 1 || ring.available() != 1)
        return EXIT_FAILURE;
    ring.clear();
    if (ring.available() != 0) return EXIT_FAILURE;

    const std::array<float, 4> queued = {5.0f, 6.0f, 7.0f, 8.0f};
    if (ring.push(queued.data(), queued.size()) != queued.size())
        return EXIT_FAILURE;
    if (ring.peak_available() != queued.size()) return EXIT_FAILURE;
    if (ring.discard_oldest(2) != 2) return EXIT_FAILURE;
    if (ring.pop(output.data(), output.size()) != 2) return EXIT_FAILURE;
    if (output[0] != 7.0f || output[1] != 8.0f) return EXIT_FAILURE;

    return EXIT_SUCCESS;
}
