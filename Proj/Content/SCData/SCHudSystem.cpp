#include "Content/pch.h"
#include "SCHudSystem.h"

#include <Engine/Core/Debug.h>

#include <Engine/Manager/RenderManager.h>
#include <Engine/Manager/ResourceManager.h>

#include <Engine/Render/RenderPass/UIPass.h>

#include <Engine/Resource/GPU/Buffer/Texture2D.h>
#include <Engine/Resource/GPU/Shader/PixelShader.h>

#include <Content/SCData/Constants.h>
#include <Content/SCData/Format/MPQ/MPQFileSystem.h>
#include <Content/SCData/Format/PcxFile.h>

#include <Content/SCData/SCIndexTexture.h>

#include <SCSimulator/Include/SCSimulatorTypes.h>

#include <algorithm>
#include <array>
#include <format>
#include <string>
#include <vector>

namespace sc
{
	namespace
	{
		// TODO: 로컬 플레이어 종족으로 교체. 라이브 모드의 PlayerData::race는 5(미정)일 수 있어 지금은 콘솔과 같이 테란 고정
		constexpr SCSim::PlayerRace kHudRace = SCSim::PlayerRace::Terran;

		// 자원·인구수 칸. rez\statres.bin의 값(다이얼로그 x 220 + 라벨 x)이며 오른쪽 칸부터 채움
		constexpr int32_t kResourceSlotRightX = 572;
		constexpr int32_t kResourceSlotSpacing = 68;

		// 칸 안에서의 위치. 원작 캡처와 픽셀 단위로 일치 확인
		constexpr int32_t kResourceY = 3;
		constexpr int32_t kResourceTextOffsetX = 16;

		// game\icons.grp 프레임. 가스와 인구수는 PlayerRace를 더해서 사용
		constexpr uint32_t kIconMinerals = 0;
		constexpr uint32_t kIconGasBase = 1;
		constexpr uint32_t kIconSupplyBase = 4;
		constexpr uint32_t kIconCount = 12;

		constexpr int32_t kMaxSupply = 200;		// 표시되는 최대 공급량
	}

	SCHudSystem::SCHudSystem()
	{}

	SCHudSystem::~SCHudSystem()
	{}

	bool SCHudSystem::Init(const MPQFileSystem& mpq_fs)
	{
		using namespace engine;

		palette_ps_ = ResourceManager::GetInst().Load<PixelShader>("Shader/SCUI_PS.cso");
		if (palette_ps_ == nullptr)
		{
			ERR_MSG("SCHudSystem: SCUI_PS 로드 실패");
			return false;
		}

		// TODO: 로컬 플레이어 종족에 맞는 콘솔 선택 (tconsole / zconsole / pconsole). PlayerData에 종족 추가 후
		if (!LoadPcx(mpq_fs, L"game\\tconsole.pcx", console_pcx_))
		{
			return false;
		}

		console_texture_ = CreateIndexTexture({ console_pcx_.width(), console_pcx_.height() }, DXGI_FORMAT_R8_UINT, 1, console_pcx_.pixels());
		if (console_texture_ == nullptr)
		{
			return false;
		}

		// 콘솔 이미지는 화면 전체 크기로 만들어져 있음 (위쪽은 투명)
		if (console_texture_->GetWidth() != static_cast<uint32_t>(kResolutionWidth) ||
			console_texture_->GetHeight() != static_cast<uint32_t>(kResolutionHeight))
		{
			ERR_MSG("SCHudSystem: 콘솔 이미지 크기가 화면과 다름 ({}x{})", console_texture_->GetWidth(), console_texture_->GetHeight());
			return false;
		}

		if (!LoadIcons(mpq_fs))
		{
			return false;
		}

		if (!minimap_.Init())
		{
			return false;
		}

		return font10_.Init(ResourceManager::GetInst().GetResourceDir() / "SCFont" / "font10.fnt");
	}

	void SCHudSystem::Draw(const SCSim::PlayerData& local_player) const
	{
		using namespace engine;

		UIPass& ui_pass = RenderManager::GetInst().GetUIPass();

		DrawConsole(ui_pass);
		minimap_.Draw(ui_pass);
		DrawResources(ui_pass, local_player);
	}

	void SCHudSystem::DrawConsole(engine::UIPass& ui_pass) const
	{
		using namespace engine;

		ASSERT(console_texture_ != nullptr && palette_ps_ != nullptr);

		UIQuad console = {};
		console.src_rect = float4(0.0f, 0.0f, static_cast<float>(console_texture_->GetWidth()), static_cast<float>(console_texture_->GetHeight()));
		console.dest_rect = console.src_rect;	// 원작 좌표와 1:1
		console.color = PackUIColor(255, 255, 255);
		ui_pass.Push(console, console_texture_, palette_ps_);
	}

	void SCHudSystem::DrawResources(engine::UIPass& ui_pass, const SCSim::PlayerData& local_player) const
	{
		struct ResourceItem
		{
			uint32_t icon = 0;
			std::string value;
			SCTextColor value_color = {};
			std::string suffix;		// value 뒤에 이어서 항상 초록색으로 출력
		};
		std::array<ResourceItem, 2 + SCSim::kRaceCount> items = {};	// 미네랄, 가스, 종족별 인구수
		size_t item_count = 0;

		items[item_count++] = { kIconMinerals, std::format("{}", local_player.minerals), SCTextColor::Green,{} };
		items[item_count++] = { kIconGasBase + static_cast<uint32_t>(kHudRace), std::format("{}", local_player.gas), SCTextColor::Green,{} };

		// 원작 캡처 순서: 프로토스 → 테란 → 저그 (PlayerRace의 역순)
		for (int32_t race = SCSim::kRaceCount - 1; race >= 0; --race)
		{
			const SCSim::Fp1 supply_available = local_player.supply_available[race];

			// 다른 종족은 공급량이 생긴 뒤부터 표시 (스타팅 건물을 완성하면 표시되기 시작)
			if (race != static_cast<int32_t>(kHudRace) && supply_available.raw == 0)
			{
				continue;
			}

			const int32_t used = local_player.supply_used[race].Ceil();		// 0.5는 반올림 (저글링 등)
			const int32_t available = std::min(supply_available.Floor(), kMaxSupply);

			// 원작 확인: 초과하면 사용량 숫자만 빨간색, "/공급량"은 그대로 초록색
			const SCTextColor used_color = (available < used) ? SCTextColor::Red : SCTextColor::Green;
			items[item_count++] = { kIconSupplyBase + static_cast<uint32_t>(race), std::format("{}", used), used_color, std::format("/{}", available) };
		}

		// 오른쪽 끝 칸에 마지막 항목이 오도록 정렬
		const int32_t left_x = kResourceSlotRightX - kResourceSlotSpacing * (static_cast<int32_t>(item_count) - 1);

		// 텍스처가 바뀔 때마다 드로우가 나뉘므로 아이콘을 먼저 모아서 제출
		for (size_t i = 0; i < item_count; ++i)
		{
			DrawIcon(ui_pass, items[i].icon, int2{ left_x + kResourceSlotSpacing * static_cast<int32_t>(i), kResourceY });
		}
		for (size_t i = 0; i < item_count; ++i)
		{
			const int32_t text_x = left_x + kResourceSlotSpacing * static_cast<int32_t>(i) + kResourceTextOffsetX;
			const int32_t suffix_x = font10_.Draw(ui_pass, items[i].value, int2{ text_x, kResourceY }, items[i].value_color);
			font10_.Draw(ui_pass, items[i].suffix, int2{ suffix_x, kResourceY }, SCTextColor::Green);
		}
	}

	void SCHudSystem::DrawIcon(engine::UIPass& ui_pass, uint32_t frame, int2 pos) const
	{
		using namespace engine;

		ASSERT(icon_texture_ != nullptr && frame < icon_frames_.size());
		const GrpFrameInfo& info = icon_frames_[frame];

		UIQuad quad = {};
		quad.src_rect = float4(static_cast<float>(frame * icon_canvas_width_ + info.offset_x), static_cast<float>(info.offset_y),
			static_cast<float>(info.width), static_cast<float>(info.height));
		quad.dest_rect = float4(static_cast<float>(pos.x), static_cast<float>(pos.y),
			static_cast<float>(info.width), static_cast<float>(info.height));
		quad.color = PackUIColor(255, 255, 255);
		ui_pass.Push(quad, icon_texture_, palette_ps_);
	}

	bool SCHudSystem::IsOverUI(int2 screen_pos) const
	{
		const int32_t width = static_cast<int32_t>(console_pcx_.width());
		const int32_t height = static_cast<int32_t>(console_pcx_.height());

		// 창 밖일 경우 early return
		if (screen_pos.x < 0 || width <= screen_pos.x || screen_pos.y < 0 || height <= screen_pos.y)
		{
			return false;
		}

		// SCUI_PS의 discard 조건과 동일: 인덱스 0 = 투명
		const size_t pixel_idx = static_cast<size_t>(screen_pos.y) * static_cast<size_t>(width) + static_cast<size_t>(screen_pos.x);
		return console_pcx_.pixels()[pixel_idx] != 0;
	}

	bool SCHudSystem::LoadPcx(const MPQFileSystem& mpq_fs, const std::filesystem::path& pcx_path, PcxFile& out_pcx) const
	{
		const auto file = mpq_fs.ReadFile(pcx_path);
		if (!file.has_value())
		{
			ERR_MSG("SCHudSystem: 파일을 읽지 못함 [{}]", pcx_path.string());
			return false;
		}

		if (!out_pcx.Load(*file))
		{
			ERR_MSG("SCHudSystem: PCX 디코딩 실패 [{}]", pcx_path.string());
			return false;
		}
		return true;
	}

	bool SCHudSystem::LoadIcons(const MPQFileSystem& mpq_fs)
	{
		const std::filesystem::path path = L"game\\icons.grp";

		auto file = mpq_fs.ReadFile(path);
		if (!file.has_value())
		{
			ERR_MSG("SCHudSystem: 파일을 읽지 못함 [{}]", path.string());
			return false;
		}

		GrpFile grp;
		if (!grp.Load(std::move(*file), GrpFormat::Raw))
		{
			ERR_MSG("SCHudSystem: GRP 디코딩 실패 [{}]", path.string());
			return false;
		}
		if (grp.FrameCount() < kIconCount)
		{
			ERR_MSG("SCHudSystem: 아이콘 프레임 부족 ({}개) [{}]", grp.FrameCount(), path.string());
			return false;
		}

		// 프레임 캔버스를 가로로 이어 붙임. R = WPE 인덱스(0이면 투명)라 SCUI_PS를 그대로 사용
		const uint2 texture_size = { grp.FrameCount() * grp.Width(), grp.Height() };
		const size_t row_pitch = static_cast<size_t>(texture_size.x) * GrpFile::kBytesPerPixel;
		std::vector<uint8_t> pixels(row_pitch * texture_size.y, 0);

		icon_frames_.clear();
		icon_frames_.reserve(grp.FrameCount());
		for (uint32_t i = 0; i < grp.FrameCount(); ++i)
		{
			uint8_t* canvas = pixels.data() + static_cast<size_t>(i) * grp.Width() * GrpFile::kBytesPerPixel;
			if (!grp.DecodeFrame(i, canvas, row_pitch))
			{
				return false;
			}
			icon_frames_.push_back(grp.Frame(i));
		}
		icon_canvas_width_ = grp.Width();

		icon_texture_ = CreateIndexTexture(texture_size, DXGI_FORMAT_R8G8_UINT, static_cast<uint32_t>(GrpFile::kBytesPerPixel), pixels);
		return icon_texture_ != nullptr;
	}
}