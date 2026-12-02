#include "golden.h"

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>

#if defined(__GNUC__) || defined(__clang__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-function"
#pragma GCC diagnostic ignored "-Wmissing-field-initializers"
#pragma GCC diagnostic ignored "-Wsign-compare"
#pragma GCC diagnostic ignored "-Wunused-parameter"
#pragma GCC diagnostic ignored "-Wimplicit-fallthrough"
#endif
#define STB_IMAGE_IMPLEMENTATION
#define STBI_NO_GIF
#define STBI_NO_LINEAR
#define STBI_NO_HDR
#include "stb_image.h"
#if defined(__GNUC__) || defined(__clang__)
#pragma GCC diagnostic pop
#endif

namespace uitest {
namespace {

uint32_t crc32_update(uint32_t crc, const uint8_t* p, size_t n) {
    static uint32_t table[256];
    static bool init = false;
    if (!init) {
        for (uint32_t i = 0; i < 256; i++) {
            uint32_t c = i;
            for (int k = 0; k < 8; k++)
                c = (c & 1) ? 0xEDB88320u ^ (c >> 1) : c >> 1;
            table[i] = c;
        }
        init = true;
    }
    for (size_t i = 0; i < n; i++)
        crc = table[(crc ^ p[i]) & 0xFF] ^ (crc >> 8);
    return crc;
}

void put32(std::vector<uint8_t>& v, uint32_t x) {
    v.push_back((uint8_t)(x >> 24));
    v.push_back((uint8_t)(x >> 16));
    v.push_back((uint8_t)(x >> 8));
    v.push_back((uint8_t)x);
}

void chunk(std::vector<uint8_t>& out, const char type[4], const std::vector<uint8_t>& data) {
    put32(out, (uint32_t)data.size());
    std::vector<uint8_t> td(type, type + 4);
    td.insert(td.end(), data.begin(), data.end());
    out.insert(out.end(), td.begin(), td.end());
    put32(out, ~crc32_update(0xFFFFFFFFu, td.data(), td.size()));
}

bool write_file(const std::string& path, const std::vector<uint8_t>& bytes) {
    FILE* f = std::fopen(path.c_str(), "wb");
    if (!f)
        return false;
    bool ok = std::fwrite(bytes.data(), 1, bytes.size(), f) == bytes.size();
    return std::fclose(f) == 0 && ok;
}

void make_dirs(const std::string& dir) {
    std::error_code ec;
    std::filesystem::create_directories(dir, ec);
}

bool env_on(const char* name) {
    const char* v = std::getenv(name);
    return v && *v && std::strcmp(v, "0") != 0;
}

} // namespace

bool png_write(const std::string& path, const Image& img) {
    // Raw scanlines with filter byte 0, wrapped in stored deflate blocks (no compression, no external library).
    std::vector<uint8_t> raw;
    raw.reserve((size_t)img.h * ((size_t)img.w * 4 + 1));
    for (int y = 0; y < img.h; y++) {
        raw.push_back(0);
        const uint8_t* row = &img.rgba[(size_t)y * (size_t)img.w * 4];
        raw.insert(raw.end(), row, row + (size_t)img.w * 4);
    }
    std::vector<uint8_t> z = {0x78, 0x01};
    uint32_t a = 1, b = 0;
    for (uint8_t c : raw) {
        a = (a + c) % 65521u;
        b = (b + a) % 65521u;
    }
    size_t pos = 0;
    do {
        size_t n = raw.size() - pos;
        if (n > 65535)
            n = 65535;
        bool last = pos + n == raw.size();
        z.push_back(last ? 1 : 0);
        z.push_back((uint8_t)(n & 0xFF));
        z.push_back((uint8_t)(n >> 8));
        z.push_back((uint8_t)(~n & 0xFF));
        z.push_back((uint8_t)((~n >> 8) & 0xFF));
        z.insert(z.end(), raw.begin() + (long)pos, raw.begin() + (long)(pos + n));
        pos += n;
    } while (pos < raw.size());
    put32(z, (b << 16) | a);

    std::vector<uint8_t> out = {0x89, 'P', 'N', 'G', 0x0D, 0x0A, 0x1A, 0x0A};
    std::vector<uint8_t> ihdr;
    put32(ihdr, (uint32_t)img.w);
    put32(ihdr, (uint32_t)img.h);
    ihdr.push_back(8); // depth
    ihdr.push_back(6); // RGBA
    ihdr.push_back(0);
    ihdr.push_back(0);
    ihdr.push_back(0);
    chunk(out, "IHDR", ihdr);
    chunk(out, "IDAT", z);
    chunk(out, "IEND", {});
    return write_file(path, out);
}

bool png_read(const std::string& path, Image& img) {
    int w = 0, h = 0, n = 0;
    unsigned char* px = stbi_load(path.c_str(), &w, &h, &n, 4);
    if (!px)
        return false;
    img = Image(w, h);
    std::memcpy(img.rgba.data(), px, img.rgba.size());
    stbi_image_free(px);
    return true;
}

bool golden_check(const std::string& golden_dir, const std::string& out_dir, const std::string& name,
                  const Image& actual, const GoldenOptions& opt, std::string* msg) {
    std::string gpath = golden_dir + "/" + name + ".png";
    auto fail = [&](const std::string& why) {
        std::printf("FAIL %s: %s\n", name.c_str(), why.c_str());
        if (msg)
            *msg = why;
        return false;
    };
    if (env_on("UPDATE_GOLDEN")) {
        make_dirs(golden_dir);
        if (!png_write(gpath, actual))
            return fail("cannot write " + gpath);
        std::printf("UPDATED %s\n", gpath.c_str());
        return true;
    }
    make_dirs(out_dir);
    Image gold;
    if (!png_read(gpath, gold)) {
        png_write(out_dir + "/" + name + ".actual.png", actual);
        return fail("no golden at " + gpath + " (run with UPDATE_GOLDEN=1); actual in " + out_dir);
    }
    if (gold.w != actual.w || gold.h != actual.h) {
        png_write(out_dir + "/" + name + ".actual.png", actual);
        return fail("size " + std::to_string(actual.w) + "x" + std::to_string(actual.h) + " but golden is " +
                    std::to_string(gold.w) + "x" + std::to_string(gold.h));
    }
    Image diff(actual.w, actual.h);
    size_t bad = 0, total = (size_t)actual.w * (size_t)actual.h;
    int worst = 0;
    for (size_t i = 0; i < total; i++) {
        int m = 0;
        for (int c = 0; c < 4; c++) {
            int d = (int)actual.rgba[i * 4 + c] - (int)gold.rgba[i * 4 + c];
            if (d < 0)
                d = -d;
            if (d > m)
                m = d;
        }
        if (m > worst)
            worst = m;
        uint8_t* o = &diff.rgba[i * 4];
        if (m > opt.tolerance) {
            bad++;
            o[0] = 255, o[1] = 0, o[2] = 0, o[3] = 255;
        } else {
            o[0] = (uint8_t)(actual.rgba[i * 4 + 0] / 4 + (m > 0 ? 64 : 0));
            o[1] = (uint8_t)(actual.rgba[i * 4 + 1] / 4);
            o[2] = (uint8_t)(actual.rgba[i * 4 + 2] / 4);
            o[3] = 255;
        }
    }
    double ratio = total ? (double)bad / (double)total : 0.0;
    if (ratio > opt.max_ratio) {
        png_write(out_dir + "/" + name + ".actual.png", actual);
        png_write(out_dir + "/" + name + ".diff.png", diff);
        char buf[200];
        std::snprintf(buf, sizeof buf, "%zu of %zu pixels differ by more than %d (worst %d, ratio %.5f > %.5f); diff in %s",
                      bad, total, opt.tolerance, worst, ratio, opt.max_ratio, out_dir.c_str());
        return fail(buf);
    }
    std::printf("ok %s (worst channel diff %d, %zu pixels over tolerance)\n", name.c_str(), worst, bad);
    return true;
}

} // namespace uitest
