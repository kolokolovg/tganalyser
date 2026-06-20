#pragma once

#include <array>
#include <chrono>
#include <cstdint>
#include <iomanip>
#include <random>
#include <sstream>
#include <string>

// Generates UUIDv7 strings without external dependencies.
// Format:
//   48 bits: Unix timestamp in milliseconds
//   4 bits:  version (0111 -> 0x7)
//   12 bits: random
//   2 bits:  variant (10)
//   62 bits: random
inline std::string generate_uuidv7() {
    using clock = std::chrono::system_clock;
    const auto now = clock::now();
    const auto millis = std::chrono::duration_cast<std::chrono::milliseconds>(
                            now.time_since_epoch())
                            .count();

    thread_local std::random_device rd;
    thread_local std::mt19937_64 gen(rd());
    thread_local std::uniform_int_distribution<std::uint64_t> dist;

    const std::uint64_t rand_a = dist(gen) & 0x0FFFULL;
    const std::uint64_t rand_b = dist(gen);

    std::array<std::uint8_t, 16> uuid{};

    // Timestamp (48 bits, big-endian)
    uuid[0] = static_cast<std::uint8_t>((millis >> 40) & 0xFF);
    uuid[1] = static_cast<std::uint8_t>((millis >> 32) & 0xFF);
    uuid[2] = static_cast<std::uint8_t>((millis >> 24) & 0xFF);
    uuid[3] = static_cast<std::uint8_t>((millis >> 16) & 0xFF);
    uuid[4] = static_cast<std::uint8_t>((millis >> 8) & 0xFF);
    uuid[5] = static_cast<std::uint8_t>(millis & 0xFF);

    // Version 7 + 12 bits random
    uuid[6] = static_cast<std::uint8_t>(0x70 | ((rand_a >> 8) & 0x0F));
    uuid[7] = static_cast<std::uint8_t>(rand_a & 0xFF);

    // Variant 10 + 62 bits random
    uuid[8] = static_cast<std::uint8_t>(0x80 | ((rand_b >> 56) & 0x3F));
    uuid[9] = static_cast<std::uint8_t>((rand_b >> 48) & 0xFF);
    uuid[10] = static_cast<std::uint8_t>((rand_b >> 40) & 0xFF);
    uuid[11] = static_cast<std::uint8_t>((rand_b >> 32) & 0xFF);
    uuid[12] = static_cast<std::uint8_t>((rand_b >> 24) & 0xFF);
    uuid[13] = static_cast<std::uint8_t>((rand_b >> 16) & 0xFF);
    uuid[14] = static_cast<std::uint8_t>((rand_b >> 8) & 0xFF);
    uuid[15] = static_cast<std::uint8_t>(rand_b & 0xFF);

    std::ostringstream oss;
    for (std::size_t i = 0; i < uuid.size(); ++i) {
        if (i == 4 || i == 6 || i == 8 || i == 10) {
            oss << '-';
        }
        oss << std::hex << std::setw(2) << std::setfill('0')
            << static_cast<int>(uuid[i]);
    }

    return oss.str();
}
