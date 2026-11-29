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
    return ring.available() == 0 ? EXIT_SUCCESS : EXIT_FAILURE;
}
