#pragma once
#include <Engine/Core/CoreMinimal.h>
#include <Engine/Core/Math.h>

#include <cstdint>
#include <memory>
#include <span>
#include <vector>

namespace engine
{
	class PixelShader;
	class TypedBuffer;
	class UIPass;
}

namespace SCSim
{
	struct MegatileState;
}

namespace sc
{
	// 콘솔의 미니맵. CPU에서 WPE 인덱스 버퍼 한 장으로 합성해 UIPass로 출력
	// 좌표는 원작 화면 좌표(640x480, 왼쪽 위 원점)
	class SCMinimap
	{
	public:
		SCMinimap();
		~SCMinimap();

		[[nodiscard]] bool Init();

		// 맵 로드 시 1회. terrain_colors, creep_colors: SCMap의 minimap_terrain_colors, minimap_creep_colors
		// 메가타일마다 WPE 인덱스 2x2개, 맵 전체를 (가로 x 2) x (세로 x 2) 이미지처럼 행 우선으로 저장
		void SetMap(uint2 map_size_megatile, std::vector<uint8_t> terrain_colors, std::vector<uint8_t> creep_colors);

		// 지형·크립을 합성해 GPU에 업로드. 시뮬레이션이 진행됐을 때만 호출하면 됨
		// megatiles: SCSim_GetMegatileStates 결과. 크기가 맵과 다르면 실패
		[[nodiscard]] bool Compose(std::span<const SCSim::MegatileState> megatiles);

		// UIPass에 제출 (매 프레임). 콘솔보다 나중에 호출할 것
		// WPE를 조회하므로 맵이 로드된 뒤에만 호출. 한 번도 합성하지 않았으면 그리지 않음
		void Draw(engine::UIPass& ui_pass) const;

	private:
		void DrawFrame(engine::UIPass& ui_pass) const;

		std::shared_ptr<engine::PixelShader> minimap_ps_ = {};
		std::shared_ptr<engine::PixelShader> solid_ps_ = {};		// 테두리용 단색 PS
		std::shared_ptr<engine::TypedBuffer> pixel_buffer_ = {};	// R8_UINT, WPE 인덱스

		uint2 map_size_megatile_ = {};
		std::vector<uint8_t> terrain_colors_ = {};
		std::vector<uint8_t> creep_colors_ = {};

		// 미니맵 영역 안에서 맵이 그려지는 위치와 크기 (화면 픽셀)
		int2 draw_pos_ = {};
		uint2 draw_size_ = {};

		std::vector<uint8_t> pixels_ = {};		// 합성용. draw_size_ 크기, 행 우선
		bool is_composed_ = {};
	};
}