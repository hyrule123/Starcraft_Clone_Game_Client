#pragma once
#include <Engine/Core/CoreMinimal.h>
#include <Engine/Core/Math.h>

#include <Content/SCData/Format/FntFile.h>

#include <filesystem>
#include <memory>
#include <string_view>

namespace engine
{
	class PixelShader;
	class Texture2D;
	class UIPass;
}

namespace sc
{
	// tfontgam.pcx의 색 번호 (행 * 8 + 열, 0~23)
	enum class SCTextColor : uint32_t
	{
		Red = 4,	// 공급량을 초과한 인구수 (원작 캡처와 픽셀 단위로 일치 확인)
		Green = 5,	// 자원·인구수 (원작 캡처와 픽셀 단위로 일치 확인)
	};

	// 원작 비트맵 폰트(.fnt) 하나. 글자를 아틀라스 한 장에 모아 UIPass로 출력
	class SCFont
	{
	public:
		SCFont();
		~SCFont();

		// fnt_path: 평문 .fnt 파일의 디스크 경로 (stardat.mpq의 폰트는 암호화되어 있어 사용 불가)
		[[nodiscard]] bool Init(const std::filesystem::path& fnt_path);

		// pos: 첫 글자 칸의 왼쪽 위 (원작 화면 좌표). 한 줄만 지원
		// tfontgam과 WPE를 조회하므로 맵이 로드된 뒤에만 호출
		// 반환: 이어서 그릴 글자의 x (한 줄 안에서 색을 바꿀 때 사용)
		int32_t Draw(engine::UIPass& ui_pass, std::string_view text, int2 pos, SCTextColor color) const;

		// Draw가 사용하는 폭(픽셀). 마지막 글자 뒤의 간격은 제외
		[[nodiscard]] int32_t MeasureWidth(std::string_view text) const;

	private:
		[[nodiscard]] bool CreateAtlas();

		// 아틀라스에서 글자 칸의 왼쪽 위
		uint2 GetAtlasPos(uint32_t glyph_index) const;

		// 다음 글자까지의 이동 거리
		int32_t GetAdvance(uint8_t code) const;

		FntFile fnt_ = {};
		std::shared_ptr<engine::Texture2D> atlas_ = {};
		std::shared_ptr<engine::PixelShader> text_ps_ = {};
	};
}