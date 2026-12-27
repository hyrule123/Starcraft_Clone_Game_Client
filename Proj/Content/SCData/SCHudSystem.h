#pragma once
#include <Engine/Core/CoreMinimal.h>

#include <Engine/Core/Math.h>

#include <Content/SCData/Format/PcxFile.h>

#include <filesystem>
#include <memory>

namespace engine
{
	class PixelShader;
	class Texture2D;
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
		void Draw() const;

	private:
		[[nodiscard]] bool LoadPcx(const MPQFileSystem& mpq_fs, const std::filesystem::path& pcx_path, PcxFile& out_pcx) const;

		// PCX → WPE 인덱스 텍스처(R8_UINT). 실패 시 nullptr
		std::shared_ptr<engine::Texture2D> CreateIndexTexture(const PcxFile& pcx) const;

		std::shared_ptr<engine::PixelShader> palette_ps_ = {};
		std::shared_ptr<engine::Texture2D> console_texture_ = {};

		PcxFile console_pcx_ = {};		// 마우스 판정용. console_texture_와 같은 이미지
	};
}