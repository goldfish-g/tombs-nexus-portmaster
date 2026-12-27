#pragma once

// Stands in for Mbed TLS in the tests: any 32 bytes that tell contents apart
// do there.

#include <stddef.h>
#include <stdint.h>

static int mbedtls_sha256(
    const unsigned char *const data, const size_t size,
    unsigned char *const out, const int is224)
{
    uint64_t hash = 1469598103934665603ull;
    for (size_t i = 0; i < size; i++) {
        hash = (hash ^ data[i]) * 1099511628211ull;
    }
    for (int i = 0; i < 32; i++) {
        hash = (hash ^ (hash >> 29)) * 0x9E3779B97F4A7C15ull + (uint64_t)i;
        out[i] = (unsigned char)(hash >> 56);
    }
    return 0;
}
