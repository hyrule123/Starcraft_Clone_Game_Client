#include "Content/pch.h"
#include "SCFont.h"

#include <Engine/Core/Debug.h>

#include <Engine/Manager/ResourceManager.h>

#include <Engine/Render/RenderPass/UIPass.h>

#include <Engine/Resource/GPU/Buffer/Texture2D.h>
#include <Engine/Resource/GPU/Shader/PixelShader.h>

#include <Engine/Util/file_system.h>

#include <Content/HLSL/SCCommon.hlsli>

#include <Content/SCData/SCIndexTexture.h>

#include <algorithm>
#include <vector>

namespace sc
{
	namespace
	{
		constexpr uint32_t kAtlasColumns = 16;

		constexpr int32_t kLetterSpacing = 1;	// 원작 캡처로 확인

		// 공백은 .fnt에 그림이 없어 폭을 따로 정해야 함
		// TODO: 임시 값. 공백이 들어가는 문자열을 출력할 때 원작과 대조할 것
		constexpr int32_t kSpaceWidth = 4;
	}

	SCFont::SCFont()
	{}

	SCFont::~SCFont()
	{}

	bool SCFont::Init(const std::filesystem::path& fnt_path)
	{
		using namespace engine;

		text_ps_ = ResourceManager::GetInst().Load<PixelShader>("Shader/SCUIText_PS.cso");
		if (text_ps_ == nullptr)
		{
			ERR_MSG("SCFont: SCUIText_PS 로드 실패");
			return false;
		}

		const std::vector<uint8_t> bytes = file_system::ReadAllBytes(fnt_path);
		if (bytes.empty())
		{
			ERR_MSG("SCFont: 파일을 읽지 못함. 원작 Install.exe의 files\\font에서 추출해 둘 것 [{}]", fnt_path.string());
			return false;
		}

		if (!fnt_.Load(bytes))
		{
			ERR_MSG("SCFont: 폰트 디코딩 실패 [{}]", fnt_path.string());
			return false;
		}

		return CreateAtlas();
	}

	int32_t SCFont::Draw(engine::UIPass& ui_pass, std::string_view text, int2 pos, SCTextColor color) const
	{
		using namespace engine;

		ASSERT(atlas_ != nullptr && text_ps_ != nullptr);
		ASSERT(static_cast<uint32_t>(color) < kPaletteTFontGamCount / 8);

		int32_t pen_x = pos.x;
		for (const char ch : text)
		{
			const uint8_t code = static_cast<uint8_t>(ch);
			const FntGlyph* glyph = fnt_.FindGlyph(code);

			if (glyph != nullptr && !glyph->IsEmpty())
			{
				const uint2 atlas_pos = GetAtlasPos(code - fnt_.first_code());

				UIQuad quad = {};
				quad.src_rect = float4(static_cast<float>(atlas_pos.x), static_cast<float>(atlas_pos.y),
					static_cast<float>(glyph->width), static_cast<float>(glyph->height));
				quad.dest_rect = float4(static_cast<float>(pen_x + glyph->offset_x), static_cast<float>(pos.y + glyph->offset_y),
					static_cast<float>(glyph->width), static_cast<float>(glyph->height));	// 텍셀과 1:1
				quad.color = PackUIColor(255, 255, 255);
				quad.user_data = static_cast<uint32_t>(color);
				ui_pass.Push(quad, atlas_, text_ps_);
			}

			pen_x += GetAdvance(code);
		}
		return pen_x;
	}

	int32_t SCFont::MeasureWidth(std::string_view text) const
	{
		if (text.empty())
		{
			return 0;
		}

		int32_t width = 0;
		for (const char ch : text)
		{
			width += GetAdvance(static_cast<uint8_t>(ch));
		}
		return std::max(0, width - kLetterSpacing);
	}

	bool SCFont::CreateAtlas()
	{
		const uint32_t cell_width = fnt_.max_width();
		const uint32_t cell_height = fnt_.max_height();
		const uint32_t rows = (fnt_.glyph_count() + kAtlasColumns - 1) / kAtlasColumns;
		const uint2 atlas_size = { kAtlasColumns * cell_width, rows * cell_height };

		// 글자는 칸의 왼쪽 위에 붙여서 배치 (offset은 Draw에서 적용)
		std::vector<uint8_t> pixels(static_cast<size_t>(atlas_size.x) * atlas_size.y, 0);
		for (uint32_t i = 0; i < fnt_.glyph_count(); ++i)
		{
			const FntGlyph* glyph = fnt_.FindGlyph(static_cast<uint8_t>(fnt_.first_code() + i));
			ASSERT(glyph != nullptr);
			if (glyph->IsEmpty())
			{
				continue;
			}

			const std::span<const uint8_t> glyph_pixels = fnt_.GetPixels(*glyph);
			const uint2 atlas_pos = GetAtlasPos(i);
			for (uint32_t row = 0; row < glyph->height; ++row)
			{
				const size_t dest = static_cast<size_t>(atlas_pos.y + row) * atlas_size.x + atlas_pos.x;
				std::copy_n(glyph_pixels.begin() + static_cast<size_t>(row) * glyph->width, glyph->width, pixels.begin() + dest);
			}
		}

		atlas_ = CreateIndexTexture(atlas_size, DXGI_FORMAT_R8_UINT, 1, pixels);
		return atlas_ != nullptr;
	}

	uint2 SCFont::GetAtlasPos(uint32_t glyph_index) const
	{
		return { glyph_index % kAtlasColumns * fnt_.max_width(), glyph_index / kAtlasColumns * fnt_.max_height() };
	}

	int32_t SCFont::GetAdvance(uint8_t code) const
	{
		const FntGlyph* glyph = fnt_.FindGlyph(code);
		if (glyph == nullptr)
		{
			return 0;	// 폰트에 없는 제어 문자 등은 무시
		}
		return (glyph->IsEmpty() ? kSpaceWidth : static_cast<int32_t>(glyph->width)) + kLetterSpacing;
	}
}