#include "Content/pch.h"
#include "FntFile.h"

#include <Engine/Core/Debug.h>

#include <cstring>

namespace sc
{
    namespace
    {
        // 헤더: "FONT", 첫 코드(1), 마지막 코드(1), 최대 폭(1), 최대 높이(1)
        constexpr size_t kHeaderSize = 8;
        constexpr char kMagic[4] = { 'F', 'O', 'N', 'T' };

        constexpr size_t kGlyphHeaderSize = 4;  // 폭, 높이, offset_x, offset_y

        // 픽셀 1바이트: 상위 5비트 = 건너뛸 투명 픽셀 수, 하위 3비트 = 그다음 픽셀의 값
        constexpr uint32_t kSkipShift = 3;
        constexpr uint8_t kColorMask = 0x07;
    }

    bool FntFile::Load(std::span<const uint8_t> bytes)
    {
        if (bytes.size() < kHeaderSize || std::memcmp(bytes.data(), kMagic, sizeof(kMagic)) != 0)
        {
            ERR_MSG("FNT: 식별자 불일치 또는 헤더보다 작은 파일 ({} bytes)", bytes.size());
            return false;
        }

        const uint32_t first_code = bytes[4];
        const uint32_t last_code = bytes[5];
        const uint32_t max_width = bytes[6];
        const uint32_t max_height = bytes[7];

        if (last_code < first_code || max_width == 0 || max_height == 0)
        {
            ERR_MSG("FNT: 비정상 헤더 (code {}~{}, max {}x{})", first_code, last_code, max_width, max_height);
            return false;
        }

        const size_t glyph_count = static_cast<size_t>(last_code - first_code) + 1;
        if (bytes.size() < kHeaderSize + glyph_count * sizeof(uint32_t))
        {
            ERR_MSG("FNT: 글자 위치 테이블이 파일 범위를 벗어남 (glyphs {}, size {})", glyph_count, bytes.size());
            return false;
        }

        std::vector<FntGlyph> glyphs(glyph_count);
        std::vector<uint8_t> pixels;

        for (size_t i = 0; i < glyph_count; ++i)
        {
            uint32_t glyph_offset = 0;  // 파일 시작 기준, 0이면 그림이 없는 글자
            std::memcpy(&glyph_offset, bytes.data() + kHeaderSize + i * sizeof(uint32_t), sizeof(glyph_offset));
            if (glyph_offset == 0)
            {
                continue;
            }

            if (bytes.size() < kGlyphHeaderSize || bytes.size() - kGlyphHeaderSize < glyph_offset)
            {
                ERR_MSG("FNT: 문자 {}의 위치가 파일 범위 밖", first_code + i);
                return false;
            }

            FntGlyph& glyph = glyphs[i];
            glyph.width = bytes[glyph_offset + 0];
            glyph.height = bytes[glyph_offset + 1];
            glyph.offset_x = bytes[glyph_offset + 2];
            glyph.offset_y = bytes[glyph_offset + 3];
            glyph.pixel_begin = static_cast<uint32_t>(pixels.size());

            // 아틀라스 칸을 넘어서 쓰지 않도록 거부
            if (max_width < glyph.width || max_height < glyph.height)
            {
                ERR_MSG("FNT: 문자 {}가 최대 크기를 벗어남 ({}x{} / max {}x{})",
                    first_code + i, glyph.width, glyph.height, max_width, max_height);
                return false;
            }

            const size_t pixel_count = static_cast<size_t>(glyph.width) * glyph.height;
            pixels.resize(pixels.size() + pixel_count, 0);
            uint8_t* const dest = pixels.data() + glyph.pixel_begin;

            // 건너뛰기가 행 경계를 넘을 수 있으므로 행 구분 없이 하나로 이어서 디코딩
            size_t src = static_cast<size_t>(glyph_offset) + kGlyphHeaderSize;
            size_t written = 0;
            while (written < pixel_count)
            {
                if (bytes.size() <= src)
                {
                    ERR_MSG("FNT: 문자 {}의 픽셀 데이터가 파일 끝을 넘음", first_code + i);
                    return false;
                }

                const uint8_t value = bytes[src++];
                written += value >> kSkipShift;
                if (written < pixel_count)
                {
                    dest[written] = value & kColorMask;
                }
                ++written;
            }
        }

        glyphs_ = std::move(glyphs);
        pixels_ = std::move(pixels);
        first_code_ = first_code;
        max_width_ = max_width;
        max_height_ = max_height;
        return true;
    }

    const FntGlyph* FntFile::FindGlyph(uint8_t code) const
    {
        if (code < first_code_ || glyphs_.size() <= static_cast<size_t>(code) - first_code_)
        {
            return nullptr;
        }
        return &glyphs_[static_cast<size_t>(code) - first_code_];
    }

    std::span<const uint8_t> FntFile::GetPixels(const FntGlyph& glyph) const
    {
        const size_t pixel_count = static_cast<size_t>(glyph.width) * glyph.height;
        ASSERT(glyph.pixel_begin + pixel_count <= pixels_.size());
        return std::span<const uint8_t>(pixels_).subspan(glyph.pixel_begin, pixel_count);
    }
}
