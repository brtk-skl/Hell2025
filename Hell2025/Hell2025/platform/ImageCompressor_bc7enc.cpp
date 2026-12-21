// Replaces Hell/ImageTools/ImageCompressor.cpp where Compressonator is not available (macOS, Linux).
// Only runs for images in res/textures/compress_me that have no .dds yet.

#include "Hell/ImageTools/DDS.h"
#include "Hell/ImageTools/ImageTools.h"
#include "Hell/Logging.h"

#include "bc7enc/bc7enc.h"
#include <stb_image.h>

#include <algorithm>
#include <atomic>
#include <cstdint>
#include <cstring>
#include <fstream>
#include <mutex>
#include <thread>
#include <vector>

namespace Hell::ImageTools {

    namespace {
        struct Mip {
            uint32_t width = 0;
            uint32_t height = 0;
            std::vector<uint8_t> pixels; // RGBA8
        };

        Mip Downsample(const Mip& source) {
            Mip mip;
            mip.width = std::max(1u, source.width / 2);
            mip.height = std::max(1u, source.height / 2);
            mip.pixels.resize(size_t(mip.width) * mip.height * 4);

            for (uint32_t y = 0; y < mip.height; y++) {
                for (uint32_t x = 0; x < mip.width; x++) {
                    const uint32_t x0 = std::min(x * 2, source.width - 1), x1 = std::min(x * 2 + 1, source.width - 1);
                    const uint32_t y0 = std::min(y * 2, source.height - 1), y1 = std::min(y * 2 + 1, source.height - 1);
                    for (uint32_t c = 0; c < 4; c++) {
                        const auto at = [&](uint32_t px, uint32_t py) { return uint32_t(source.pixels[(size_t(py) * source.width + px) * 4 + c]); };
                        mip.pixels[(size_t(y) * mip.width + x) * 4 + c] = uint8_t((at(x0, y0) + at(x1, y0) + at(x0, y1) + at(x1, y1) + 2) / 4);
                    }
                }
            }
            return mip;
        }

        std::vector<uint8_t> CompressBC7(const Mip& mip) {
            const uint32_t blocksX = (mip.width + 3) / 4;
            const uint32_t blocksY = (mip.height + 3) / 4;
            std::vector<uint8_t> blocks(size_t(blocksX) * blocksY * 16);
            std::atomic<uint32_t> nextRow{ 0 };

            const auto worker = [&] {
                bc7enc_compress_block_params params;
                bc7enc_compress_block_params_init(&params);
                bc7enc_compress_block_params_init_linear_weights(&params);

                for (uint32_t by = nextRow++; by < blocksY; by = nextRow++) {
                    for (uint32_t bx = 0; bx < blocksX; bx++) {
                        uint8_t texels[16 * 4];
                        for (uint32_t i = 0; i < 16; i++) {
                            const uint32_t x = std::min(bx * 4 + i % 4, mip.width - 1);
                            const uint32_t y = std::min(by * 4 + i / 4, mip.height - 1);
                            std::memcpy(texels + i * 4, &mip.pixels[(size_t(y) * mip.width + x) * 4], 4);
                        }
                        bc7enc_compress_block(&blocks[(size_t(by) * blocksX + bx) * 16], texels, &params);
                    }
                }
            };

            std::vector<std::thread> threads(std::max(1u, std::thread::hardware_concurrency()));
            for (std::thread& thread : threads) thread = std::thread(worker);
            for (std::thread& thread : threads) thread.join();
            return blocks;
        }
    }

    void CreateAndExportDDS(const std::string& inputFilepath, const std::string& outputFilepath, bool generateMipMaps) {
        static std::once_flag initialized;
        std::call_once(initialized, [] { bc7enc_compress_block_init(); });

        int width = 0, height = 0, channels = 0;
        stbi_set_flip_vertically_on_load(false);
        stbi_uc* data = stbi_load(inputFilepath.c_str(), &width, &height, &channels, 4);
        if (!data) {
            Logging::Error() << "Failed to load texture " << inputFilepath << ": " << stbi_failure_reason();
            return;
        }

        std::vector<Mip> mips(1);
        mips[0].width = uint32_t(width);
        mips[0].height = uint32_t(height);
        mips[0].pixels.assign(data, data + size_t(width) * height * 4);
        stbi_image_free(data);

        while (generateMipMaps && (mips.back().width > 1 || mips.back().height > 1)) {
            mips.push_back(Downsample(mips.back()));
        }

        DDS::Header header = {};
        header.magic = DDS::Magic;
        header.size = DDS::HeaderSize;
        header.flags = 0x1 | 0x2 | 0x4 | 0x1000 | 0x20000 | 0x80000; // caps, height, width, pixel format, mips, linear size
        header.height = uint32_t(height);
        header.width = uint32_t(width);
        header.pitchOrLinearSize = ((width + 3) / 4) * ((height + 3) / 4) * 16;
        header.mipMapCount = uint32_t(mips.size());
        header.pixelFormatSize = DDS::PixelFormatSize;
        header.pixelFormatFlags = 0x4;    // fourCC
        header.fourCC = DDS::FourCCDx10;
        header.caps = 0x1000 | (mips.size() > 1 ? 0x400008 : 0);

        DDS::HeaderDX10 dx10 = {};
        dx10.dxgiFormat = 98;             // DXGI_FORMAT_BC7_UNORM
        dx10.resourceDimension = 3;       // 2D
        dx10.arraySize = 1;

        std::ofstream file(outputFilepath, std::ios::binary);
        file.write(reinterpret_cast<const char*>(&header), sizeof(header));
        file.write(reinterpret_cast<const char*>(&dx10), sizeof(dx10));
        for (const Mip& mip : mips) {
            const std::vector<uint8_t> blocks = CompressBC7(mip);
            file.write(reinterpret_cast<const char*>(blocks.data()), std::streamsize(blocks.size()));
        }
        if (!file) Logging::Error() << "Failed to save texture " << outputFilepath;
    }
}
