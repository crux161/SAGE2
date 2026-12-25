// SPDX-License-Identifier: Zlib
// Altered SAGE2 port of raylib examples/core/core_compute_hash.c (914034f1880b).
// Copyright (c) 2025 Ramon Santamaria (@raysan5)
// Original license notice in ../../LICENSE.
#include "core.hpp"

#include <openssl/evp.h>

using namespace sample;

struct Demo final : Example {
    std::string value = "The quick brown fox jumps over the lazy dog.";
    std::array<std::string, 5> result;
    Demo() {
        controls.editing = true;
        compute();
    }
    void compute() {
        unsigned char bytes[EVP_MAX_MD_SIZE]{};
        auto data = reinterpret_cast<const unsigned char *>(value.data());
        unsigned char encoded[132]{};
        int len = EVP_EncodeBlock(encoded, data, int(value.size()));
        result[0] = std::string(reinterpret_cast<const char *>(encoded), len);
        result[1] = std::format("{:08X}", SDL_crc32(0, data, value.size()));
        const EVP_MD *algorithms[]{EVP_md5(), EVP_sha1(), EVP_sha256()};
        for (int j = 0; j < 3; j++) {
            unsigned count{};
            result[j + 2].clear();
            if (!EVP_Digest(data, value.size(), bytes, &count, algorithms[j], nullptr)) {
                result[j + 2] = "Unavailable";
                continue;
            }
            for (unsigned n = 0; n < count; n++)
                result[j + 2] += std::format("{:02X}", bytes[n]);
        }
    }
    void update(const Input &i) override {
        if (i.command() && i.pressed[SDL_SCANCODE_A])
            value.clear();
        edit(value, i, 95);
        if (i.pressed[SDL_SCANCODE_RETURN] || clicked(i, {24, 100, 752, 36}))
            compute();
    }
    void draw(Canvas &c) const override {
        c.text({24, 14}, "Input text     /     Ctrl+A clears", 18);
        c.rect({24, 47, 752, 42}, pale, 6);
        c.text({35, 57}, value, std::min(18.f, 720.f / std::max(1.f, c.width(value, 1))));
        button(c, {24, 100, 752, 36}, "Compute hashes     /     Enter", true);
        constexpr const char *names[]{"Base64", "CRC32", "MD5", "SHA1", "SHA256"};
        for (int j = 0; j < 5; j++) {
            float y = 165 + j * 50;
            c.text({25, y}, names[j], 17, gray);
            c.text({134, y}, result[j].substr(0, 64), 14);
            if (result[j].size() > 64)
                c.text({134, y + 18}, result[j].substr(64), 14);
        }
    }
    void verify() override {
        value = "abc";
        step(key(SDL_SCANCODE_RETURN));
        require(result ==
                    std::array<std::string, 5>{
                        "YWJj", "352441C2", "900150983CD24FB0D6963F7D28E17F72",
                        "A9993E364706816ABA3E25717850C26C9CD0D89D",
                        "BA7816BF8F01CFEA414140DE5DAE2223B00361A396177A9CB410FF61F20015AD"},
                "digest vectors");
    }
};

int main(int argc, char **argv) {
    Demo demo;
    return run(argc, argv, "SAGE2 / core_compute_hash", demo);
}
