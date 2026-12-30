#pragma once
#include <Engine/Core/CoreMinimal.h>

#include <Engine/Core/Math.h>

#include <Content/SCData/Format/PcxFile.h>
#include <Content/SCData/Format/GrpFile.h>

#include <Content/SCData/SCFont.h>
#include <Content/SCData/SCMinimap.h>

#include <vector>
#include <filesystem>
#include <memory>

namespace engine
{
	class PixelShader;
	class Texture2D;
	class UIPass;
}

namespace SCSim
{
	struct PlayerData;
}

namespace sc
{
	class MPQFileSystem;

	// 게임 중 화면에 고정되는 UI (콘솔, 이후 미니맵·자원·유닛 정보·명령 버튼)
	// 좌표는 원작 화면 좌표(640x480, 왼쪽 위 원점)를 그대로 사용
	class SCHudSystem
	{
	public:
		SCHudSystem();
		~SCHudSystem();

		[[nodiscard]] bool Init(const MPQFileSystem& mpq_fs);

		// 화면 좌표(640x480)가 UI 위인지. 원작처럼 콘솔의 불투명한 픽셀만 UI로 판정
		[[nodiscard]] bool IsOverUI(int2 screen_pos) const;

		// UIPass에 사각형 제출. 목록이 매 프레임 비워지므로 매 프레임 호출할 것
		// WPE를 조회하므로 맵이 로드된 뒤에만 호출
		void Draw(const SCSim::PlayerData& local_player) const;

		SCMinimap& GetMinimap() { return minimap_; }

	private:
		[[nodiscard]] bool LoadPcx(const MPQFileSystem& mpq_fs, const std::filesystem::path& pcx_path, PcxFile& out_pcx) const;

		// game\icons.grp의 모든 프레임을 가로로 이어 붙인 텍스처 생성
		[[nodiscard]] bool LoadIcons(const MPQFileSystem& mpq_fs);

		void DrawConsole(engine::UIPass& ui_pass) const;
		void DrawResources(engine::UIPass& ui_pass, const SCSim::PlayerData& local_player) const;
		void DrawIcon(engine::UIPass& ui_pass, uint32_t frame, int2 pos) const;

		std::shared_ptr<engine::PixelShader> palette_ps_ = {};
		std::shared_ptr<engine::Texture2D> console_texture_ = {};

		PcxFile console_pcx_ = {};		// 마우스 판정용. console_texture_와 같은 이미지

		// 자원·인구수 아이콘. i번 프레임의 캔버스는 x = i * icon_canvas_width_에서 시작
		std::shared_ptr<engine::Texture2D> icon_texture_ = {};
		std::vector<GrpFrameInfo> icon_frames_ = {};
		uint32_t icon_canvas_width_ = 0;

		// 폰트
		SCFont font10_ = {};

		// 미니맵
		SCMinimap minimap_ = {};
	};
}