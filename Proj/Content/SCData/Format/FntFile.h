#pragma once
#include <Engine/Core/CoreMinimal.h>

#include <span>
#include <vector>

namespace sc
{
    struct FntGlyph
    {
        uint8_t width = 0;
        uint8_t height = 0;
        uint8_t offset_x = 0;       // 글자 칸 왼쪽 위 기준
        uint8_t offset_y = 0;
        uint32_t pixel_begin = 0;   // FntFile 내부 픽셀 버퍼에서의 시작 위치

        bool IsEmpty() const { return width == 0 || height == 0; }
    };

    // 스타크래프트 비트맵 폰트(.fnt) 로더
    // 픽셀 값은 0~7이며 0은 투명, 1~7은 tfontgam.pcx에서 색을 고르는 번호
    class FntFile
    {
    public:
        FntFile() = default;

        // 원본 바이트를 보관하지 않고 로드 시 전부 디코딩하므로 span으로 받음
        bool Load(std::span<const uint8_t> bytes);

        // 파일에 들어 있는 문자 코드 범위: [first_code, first_code + glyph_count)
        uint32_t first_code() const { return first_code_; }
        uint32_t glyph_count() const { return static_cast<uint32_t>(glyphs_.size()); }

        // 글자 칸 크기. 모든 글자는 이 안에 들어감 (Load에서 검증)
        uint32_t max_width() const { return max_width_; }
        uint32_t max_height() const { return max_height_; }

        // 범위 밖의 코드면 nullptr. 범위 안이라도 공백처럼 그림이 없는 글자는 IsEmpty()
        const FntGlyph* FindGlyph(uint8_t code) const;

        // width × height, 행 우선, 여백 없음
        std::span<const uint8_t> GetPixels(const FntGlyph& glyph) const;

    private:
        std::vector<FntGlyph> glyphs_;
        std::vector<uint8_t> pixels_;
        uint32_t first_code_ = 0;
        uint32_t max_width_ = 0;
        uint32_t max_height_ = 0;
    };
}
