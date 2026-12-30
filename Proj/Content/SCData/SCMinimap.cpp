#include "Content/pch.h"
#include "SCMinimap.h"

#include <Engine/Core/Debug.h>

#include <Engine/Manager/GraphicsDevice.h>
#include <Engine/Manager/ResourceManager.h>

#include <Engine/Render/RenderPass/UIPass.h>

#include <Engine/Resource/GPU/Buffer/TypedBuffer.h>
#include <Engine/Resource/GPU/Shader/PixelShader.h>

#include <Content/SCData/Map/SCMapCommon.h>

#include <SCSimulator/Include/SCSimulatorTypes.h>

#include <algorithm>
#include <utility>

namespace sc
{
	namespace
	{
		// 미니맵 영역. rez\minimap.bin의 값이며 원작 캡처와 일치 확인
		constexpr int32_t kMinimapX = 6;
		constexpr int32_t kMinimapY = 348;
		constexpr uint32_t kMinimapSize = 128;

		// 맵이 미니맵 영역보다 작을 때 맵 바깥에 두르는 1px 테두리의 WPE 인덱스
		// 원작 확인: 같은 번호라도 타일셋에 따라 색이 다름 (예: 얼음 지형에서는 회색)
		constexpr uint8_t kFrameLightColor = 84;	// 위, 오른쪽
		constexpr uint8_t kFrameDarkColor = 153;	// 왼쪽, 아래

		// 메가타일 크기의 맵이 미니맵에서 차지하는 픽셀 크기
		// 원작 확인: 긴 변 64는 2배, 96·128은 1:1, 192·256은 1/2
		uint2 CalcDrawSize(uint2 map_size_megatile)
		{
			const uint32_t longest = std::max(map_size_megatile.x, map_size_megatile.y);
			if (longest * 2 <= kMinimapSize)
			{
				return uint2{ map_size_megatile.x * 2, map_size_megatile.y * 2 };
			}
			if (longest <= kMinimapSize)
			{
				return map_size_megatile;
			}
			return uint2{ map_size_megatile.x / 2, map_size_megatile.y / 2 };
		}

		// 단색 사각형. 미니맵 영역 밖은 잘라냄 (콘솔 그림을 덮지 않도록)
		// solid_ps: SCUISolid_PS, wpe_index: WPE 인덱스
		void PushClippedRect(engine::UIPass& ui_pass, const std::shared_ptr<engine::PixelShader>& solid_ps,
			int32_t x, int32_t y, int32_t width, int32_t height, uint8_t wpe_index)
		{
			const int32_t left = std::max(x, kMinimapX);
			const int32_t top = std::max(y, kMinimapY);
			const int32_t right = std::min(x + width, kMinimapX + static_cast<int32_t>(kMinimapSize));
			const int32_t bottom = std::min(y + height, kMinimapY + static_cast<int32_t>(kMinimapSize));
			if (right <= left || bottom <= top)
			{
				return;
			}

			UIQuad quad = {};
			quad.dest_rect = float4(static_cast<float>(left), static_cast<float>(top), static_cast<float>(right - left), static_cast<float>(bottom - top));
			quad.src_rect = float4(0.0f, 0.0f, 1.0f, 1.0f);
			quad.color = engine::PackUIColor(255, 255, 255);
			quad.user_data = wpe_index;
			ui_pass.Push(quad, nullptr, solid_ps);
		}
	}

	SCMinimap::SCMinimap()
	{}

	SCMinimap::~SCMinimap()
	{}

	bool SCMinimap::Init()
	{
		using namespace engine;

		minimap_ps_ = ResourceManager::GetInst().Load<PixelShader>("Shader/SCMinimap_PS.cso");
		if (minimap_ps_ == nullptr)
		{
			ERR_MSG("SCMinimap: SCMinimap_PS 로드 실패");
			return false;
		}

		solid_ps_ = ResourceManager::GetInst().Load<PixelShader>("Shader/SCUISolid_PS.cso");
		if (solid_ps_ == nullptr)
		{
			ERR_MSG("SCMinimap: SCUISolid_PS 로드 실패");
			return false;
		}

		// 맵 크기와 상관없이 미니맵 영역을 넘지 않으므로 최대 크기로 한 번만 생성
		pixel_buffer_ = EntityManager::CreateEntity<TypedBuffer>();
		if (!pixel_buffer_->CreateDynamicBuffer(DXGI_FORMAT_R8_UINT, kMinimapSize * kMinimapSize))
		{
			ERR_MSG("SCMinimap: 픽셀 버퍼 생성 실패");
			return false;
		}
		return true;
	}

	void SCMinimap::SetMap(uint2 map_size_megatile, std::vector<uint8_t> terrain_colors, std::vector<uint8_t> creep_colors)
	{
		const size_t color_count = static_cast<size_t>(map_size_megatile.x) * map_size_megatile.y
			* kMinimapColorsPerMegatileAxis * kMinimapColorsPerMegatileAxis;
		CHECK_F(0 < color_count && terrain_colors.size() == color_count && creep_colors.size() == color_count,
			"SCMinimap: 맵 데이터 크기 불일치 ({}x{}, terrain {}, creep {})",
			map_size_megatile.x, map_size_megatile.y, terrain_colors.size(), creep_colors.size());

		map_size_megatile_ = map_size_megatile;
		terrain_colors_ = std::move(terrain_colors);
		creep_colors_ = std::move(creep_colors);

		draw_size_ = CalcDrawSize(map_size_megatile);
		CHECK_F(0 < draw_size_.x && draw_size_.x <= kMinimapSize && 0 < draw_size_.y && draw_size_.y <= kMinimapSize,
			"SCMinimap: 지원하지 않는 맵 크기 ({}x{})", map_size_megatile.x, map_size_megatile.y);

		// 원작 확인: 작은 맵은 미니맵 영역 가운데에 놓임
		draw_pos_ = int2{
			kMinimapX + static_cast<int32_t>((kMinimapSize - draw_size_.x) / 2),
			kMinimapY + static_cast<int32_t>((kMinimapSize - draw_size_.y) / 2)
		};

		pixels_.assign(static_cast<size_t>(draw_size_.x) * draw_size_.y, 0);
		is_composed_ = false;
	}

	bool SCMinimap::Compose(std::span<const SCSim::MegatileState> megatiles)
	{
		const size_t megatile_count = static_cast<size_t>(map_size_megatile_.x) * map_size_megatile_.y;
		if (megatile_count == 0 || megatiles.size() != megatile_count)
		{
			ERR_MSG("SCMinimap: 메가타일 수가 맵과 다름 (받은 수 {}, 맵 {})", megatiles.size(), megatile_count);
			return false;
		}

		// 색 배열의 크기 (메가타일당 2x2)
		const uint2 color_size = { map_size_megatile_.x * kMinimapColorsPerMegatileAxis, map_size_megatile_.y * kMinimapColorsPerMegatileAxis };

		// 지형과 크립. 미니맵 픽셀마다 색 하나를 조회
		// 원작 확인: 2배는 2x2를 모두 사용, 1:1은 왼쪽 위 하나만, 1/2은 2x2칸 중 왼쪽 위 메가타일의 왼쪽 위 하나만 사용
		size_t pixel_idx = 0;
		for (uint32_t y = 0; y < draw_size_.y; ++y)
		{
			const uint32_t color_y = y * color_size.y / draw_size_.y;
			const uint32_t mega_y = color_y / kMinimapColorsPerMegatileAxis;
			for (uint32_t x = 0; x < draw_size_.x; ++x)
			{
				const uint32_t color_x = x * color_size.x / draw_size_.x;
				const uint32_t mega_x = color_x / kMinimapColorsPerMegatileAxis;
				const size_t color_idx = static_cast<size_t>(color_y) * color_size.x + color_x;
				const size_t mega_idx = static_cast<size_t>(mega_y) * map_size_megatile_.x + mega_x;

				const bool has_creep = (megatiles[mega_idx].flags & SCSim::MegatileFlags::HasCreep) != 0;
				pixels_[pixel_idx] = has_creep ? creep_colors_[color_idx] : terrain_colors_[color_idx];
				++pixel_idx;
			}
		}

		if (!pixel_buffer_->Upload(engine::GraphicsDevice::GetInst().GetContext(), pixels_.data(),
			static_cast<uint32_t>(sizeof(uint8_t)), static_cast<uint32_t>(pixels_.size())))
		{
			return false;
		}
		is_composed_ = true;
		return true;
	}

	void SCMinimap::Draw(engine::UIPass& ui_pass) const
	{
		if (!is_composed_)
		{
			return;
		}

		DrawFrame(ui_pass);

		UIQuad quad = {};
		quad.src_rect = float4(0.0f, 0.0f, static_cast<float>(draw_size_.x), static_cast<float>(draw_size_.y));
		quad.dest_rect = float4(static_cast<float>(draw_pos_.x), static_cast<float>(draw_pos_.y),
			static_cast<float>(draw_size_.x), static_cast<float>(draw_size_.y));
		quad.color = engine::PackUIColor(255, 255, 255);
		quad.user_data = draw_size_.x;		// 버퍼는 1차원이라 PS가 행 폭을 알아야 함
		ui_pass.Push(quad, pixel_buffer_, minimap_ps_);
	}

	void SCMinimap::DrawFrame(engine::UIPass& ui_pass) const
	{
		// 맵 바로 바깥 1px. 맵이 미니맵 영역을 꽉 채우는 방향은 영역 밖이라 그려지지 않음
		const int32_t left = draw_pos_.x - 1;
		const int32_t top = draw_pos_.y - 1;
		const int32_t width = static_cast<int32_t>(draw_size_.x) + 2;
		const int32_t height = static_cast<int32_t>(draw_size_.y) + 2;

		// 원작 확인: 왼쪽 위와 오른쪽 아래 모서리는 어두운 색 → 어두운 쪽을 나중에 그림
		PushClippedRect(ui_pass, solid_ps_, left, top, width, 1, kFrameLightColor);
		PushClippedRect(ui_pass, solid_ps_, left + width - 1, top, 1, height, kFrameLightColor);
		PushClippedRect(ui_pass, solid_ps_, left, top, 1, height, kFrameDarkColor);
		PushClippedRect(ui_pass, solid_ps_, left, top + height - 1, width, 1, kFrameDarkColor);
	}
}