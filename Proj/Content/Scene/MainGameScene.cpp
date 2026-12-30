#include "Content/pch.h"
#include "MainGameScene.h"

#include <ranges>

#include <Engine/Core/EngineMain.h>
#include <Engine/Core/Debug.h>

#include <Engine/Collision/CollisionSystem2D.h>

#include <Engine/Manager/GraphicsDevice.h>
#include <Engine/Manager/ResourceManager.h>
#include <Engine/Manager/RenderManager.h>
#include <Engine/Manager/TimeManager.h>
#include <Engine/Manager/InputManager.h>
#include <Engine/Manager/SceneManager.h>

#include <Engine/Resource/GPU/RenderTargetGroup.h>
#include <Engine/Resource/GPU/Buffer/RenderTarget.h>
#include <Engine/Resource/GPU/Buffer/DepthStencilTarget.h>
#include <Engine/Resource/GPU/Buffer/ConstantBuffer.h>
#include <Engine/Resource/GPU/Buffer/Texture2DArray.h>
#include <Engine/Resource/GPU/Shader/PixelShader.h>

#include <Engine/Render/RenderPass/MeshRenderPass.h>
#include <Engine/Render/RenderPass/BlitPass.h>

#include <Engine/Game/GameObject.h>
#include <Engine/Game/Component/Camera.h>
#include <Engine/Game/Component/Transform.h>

#include <Content/Component/SCMapRenderer.h>

#include <Content/Script/CameraMoveScript.h>

#include <Content/SCData/Constants.h>
#include <Content/SCData/SCResourceManager.h>
#include <Content/SCData/SCEffectPass.h>

#include <Content/GameObject/SCSpriteObj.h>
#include <Content/GameObject/SCImageObj.h>
#include <Content/GameObject/SCUnitObj.h>
#include <Content/GameObject/SCSelectionCircleObj.h>
#include <Content/GameObject/SCHpBarObj.h>

#include <Content/HLSL/SCCommon.hlsli>

#include <SCSimulator/Include/SCSimulatorAPI.h>

namespace // depth key
{
	// ---- 정렬 키 (31비트, 하위 → 상위) ----
	// [index 12][turret 1][y 13][elevation 5]
	// 상위 19비트 = OpenBW ui::sprite_depth_order (elevation | 지상이면 y, 공중이면 0 | turret)
	// 하위 index = 동점 처리. OpenBW는 sprite_t* 주소(힙 배치 의존)로 처리 → index 오름차순으로 결정적으로 대체
	constexpr uint32_t kIndexBits = 12;
	constexpr uint32_t kTurretBits = 1;
	constexpr uint32_t kYBits = 13;
	constexpr uint32_t kElevationBits = 5;
	constexpr uint32_t kIndexShift = 0;
	constexpr uint32_t kTurretShift = kIndexShift + kIndexBits;
	constexpr uint32_t kYShift = kTurretShift + kTurretBits;
	constexpr uint32_t kElevationShift = kYShift + kYBits;

	// ---- depth_key (17비트, 하위 → 상위) ----
	// [order 5][rank 12]
	// rank: 이번 싱크에서 보이는 스프라이트를 정렬 키로 정렬한 순위. 스프라이트마다 고유 → 키 동점 없음
	// order: 스프라이트 내 그리기 순번 (클수록 위). 보이는 이미지 + 선택 시 선택 원·체력 바 슬롯(최대 2개)을 포함
	constexpr uint32_t kOrderBits = 5;
	constexpr uint32_t kRankBits = 12;
	constexpr uint32_t kOrderShift = 0;
	constexpr uint32_t kRankShift = kOrderShift + kOrderBits;

	constexpr int32_t kGroundElevationMax = 4;	// 원작: elevation <= 4일 때만 y로 정렬

	static_assert(kElevationShift + kElevationBits <= 32, "정렬 키가 32비트를 넘음");
	static_assert(kRankShift + kRankBits <= 24, "+1 오프셋 포함 float(2^-24 정규화)로 정확히 표현 가능해야 함");
	static_assert(static_cast<uint32_t>(SCSim::kMaxSprites) <= (1u << kIndexBits));
	static_assert(static_cast<uint32_t>(SCSim::kMaxSprites) <= (1u << kRankBits));
	static_assert(static_cast<uint32_t>(SCSim::kMaxMapMegatiles) * 32u <= (1u << kYBits)); 

	uint32_t MakeSortKey(const SCSim::SpriteData& sprt_data)
	{
		ASSERT(sprt_data.elevation_level >= 0 && static_cast<uint32_t>(sprt_data.elevation_level) <= sc::Mask32(kElevationBits));
		ASSERT(sprt_data.index < static_cast<uint32_t>(SCSim::kMaxSprites));

		// Release에서 범위를 벗어나도 다른 필드를 침범하지 않도록 마스킹
		const uint32_t elevation = static_cast<uint32_t>(sprt_data.elevation_level) & sc::Mask32(kElevationBits);

		uint32_t y = 0;
		if (sprt_data.elevation_level <= kGroundElevationMax)
		{
			// 맵 높이 <= 8192는 LoadMap에서 보장
			y = static_cast<uint32_t>(std::max(sprt_data.y, 0)) & sc::Mask32(kYBits);
		}

		const uint32_t turret = (sprt_data.flags & SCSim::SpriteFlags::Turret) ? 1u : 0u;
		const uint32_t index = sprt_data.index & sc::Mask32(kIndexBits);

		return (elevation << kElevationShift) | (y << kYShift) | (turret << kTurretShift) | (index << kIndexShift);
	}

	uint32_t MakeDepthKey(uint32_t rank, uint32_t order)
	{
		ASSERT(rank <= sc::Mask32(kRankBits));
		ASSERT(order <= sc::Mask32(kOrderBits));

		return ((rank & sc::Mask32(kRankBits)) << kRankShift) | ((order & sc::Mask32(kOrderBits)) << kOrderShift);
	}
}

namespace sc
{
	namespace
	{
		// 원작 규칙: 로컬 플레이어 시점의 동맹 관계 (st.alliances[local][owner])
		// 중립 플레이어(11)·구출 플레이어는 OpenBW가 시작 시 Allied로 설정 → 별도 분기 불필요
		SelectionColorGroup GetSelectionColorGroup(int32_t owner, SCSim::Player local_player, const SCSim::PlayerData& local_player_data)
		{
			if (owner == static_cast<int32_t>(local_player))
			{
				return SelectionColorGroup::Own;
			}
			ASSERT(owner >= 0 && static_cast<size_t>(owner) < std::size(local_player_data.alliances));
			if (local_player_data.alliances[owner] != static_cast<int32_t>(SCSim::AllianceState::Enemy))
			{
				return SelectionColorGroup::NeutralOrAlly;
			}
			return SelectionColorGroup::Enemy;
		}
	}

	MainGameScene::MainGameScene()
		: Scene(MainGameScene::kClassConcreteName)
		, local_player_(SCSim::Player::_1)
		, selection_system_(this)
		, command_system_(this)
	{
	}

	MainGameScene::~MainGameScene()
	{
		if (sc_sim_ctx_)
		{
			SCSim_Destroy(sc_sim_ctx_);
			sc_sim_ctx_ = nullptr;
		}
	}

	void MainGameScene::Init()
	{
		using namespace engine;

		Super::Init();

		// ===== Collision =====
		GetCollisionSystem2D()->SetCellSize(sc::kCellSize);
		SetCollisionMask(0, 0, true);

		// ===== Camera =====
		GameObject* camobj = AddGameObject<GameObject>();
		camobj->SetName("MainCamera");
		camobj->GetTransform()->SetLocalPosition(float3(0.0f, 0.0f, -10.0f));

		Camera* cam = camobj->AddComponent<Camera>();
		Camera::ProjectionMatrixDesc proj_desc = cam->GetProjectionMatrixDesc();
		proj_desc.proj_mode = Camera::ProjectionMode::Orthographic;
		proj_desc.viewport_width = (float)sc::kResolutionWidth;
		proj_desc.viewport_height = (float)sc::kResolutionHeight;
		cam->CreateProjMatrix(proj_desc);

		CameraMoveScript* cam_script = camobj->AddComponent<CameraMoveScript>();
		camera_move_script_ = cam_script;

		SetMainCamera(cam);

		// ===== Common Info Buffer =====
		// per-frame 테이블 등록은 OnActivate()에서 진행
		sc_common_info_buffer_ = EntityManager::CreateEntity<engine::ConstantBuffer>();
		ENSURE(sc_common_info_buffer_->Create<SCCommonInfoCB>());

		// ===== Simulator / Map =====
		const auto& res_dir = ResourceManager::GetInst().GetResourceDir();
		const auto& mpq_dir = SCResourceManager::GetInst().GetMPQDir();

		sc_sim_ctx_ = SCSim_Create(mpq_dir.string().c_str());
		CHECK_F(sc_sim_ctx_ != nullptr, "Failed to create SCSimContext: {}", SCSim_GetLastError());

		// ===== HUD =====
		const bool hud_result = hud_system_.Init(SCResourceManager::GetInst().GetMPQFileSystem());
		CHECK_F(hud_result, "Failed to initialize SCHudSystem");

#define TEST_REPLAY 0

#if TEST_REPLAY
		std::filesystem::path replay_path = res_dir / "SCReplay" / "By.Flash VS Hoejja[S.G].rep";
		bool result = LoadReplay(replay_path);
		CHECK_F(result, "Failed to load replay: {}", replay_path.string());
#else

		std::filesystem::path map_path = res_dir / "SCMap" / "(4)Fighting Spirit 1.3(Tr).scx";
		bool result = LoadMap(map_path, true);
		CHECK_F(result, "Failed to load map: {}", map_path.string());

		// ↑ 최소 기본값 세팅
		// ============================================================================================================
		// ↓ 테스트용 임시 코드

				// Ally 설정
		const SCSim::PlayerData* p_data_ptr = nullptr;
		int32_t player_num = SCSim_GetPlayers(sc_sim_ctx_, &p_data_ptr);
		ASSERT(0 <= player_num);
		memcpy(player_data_.data(), p_data_ptr, sizeof(SCSim::PlayerData) * static_cast<size_t>(player_num));

		player_data_[static_cast<size_t>(SCSim::Player::_3)].alliances[static_cast<size_t>(SCSim::Player::_1)] = static_cast<int32_t>(SCSim::AllianceState::Allied);
		player_data_[static_cast<size_t>(SCSim::Player::_1)].alliances[static_cast<size_t>(SCSim::Player::_3)] = static_cast<int32_t>(SCSim::AllianceState::Allied);

		result = SCSim_PushAction(sc_sim_ctx_, SCSim::Player::_3, SCSim::MakeSetAlliances(player_data_[static_cast<size_t>(SCSim::Player::_3)].alliances, static_cast<int32_t>(player_data_.size())));
		ASSERT(result);
		result = SCSim_PushAction(sc_sim_ctx_, SCSim::Player::_1, SCSim::MakeSetAlliances(player_data_[static_cast<size_t>(SCSim::Player::_1)].alliances, static_cast<int32_t>(player_data_.size())));
		ASSERT(result);

		GameObject* misc_test_obj = AddGameObject<GameObject>();
		CHECK(misc_test_obj->AddComponent("MiscTestScript"));

#define SPAWN_MARINE 0
#define SPAWN_WRAITH 0
#define SPAWN_DARK_TEMPLAR 1
#define SPAWN_ULTRALISK 1
#define SPAWN_ZERGLING 1

#if SPAWN_MARINE
		{	// 마린
			constexpr int32_t kTestCount = 30;
			constexpr int32_t kBaseX = 2048;
			constexpr int32_t kBaseY = 2048;

			for (int32_t i = 0; i < kTestCount; ++i)
			{
				uint32_t test_id = SCSim::kInvalidUnitId;
				// 마린 충돌 폭(17px)보다 촘촘하게 → 스프라이트가 같은 y에서 겹치도록. 밀려나면 y가 달라질 수 있음
				constexpr int32_t kSpacingX = 8;
				test_id = SCSim_Debug_CreateUnit(sc_sim_ctx_, SCSim::UnitType::TerranMarine, SCSim::Player::_1, kBaseX + i * kSpacingX, kBaseY);
				CHECK_F(test_id != SCSim::kInvalidUnitId, "SCSim_Debug_CreateUnit failed: {}", SCSim_GetLastError());
			}
		}
#endif //SPAWN_MARINE


#if SPAWN_WRAITH
		{	// 테란 레이스
			constexpr int32_t kTestCount = 10;
			constexpr int32_t kBaseX = 2048;
			constexpr int32_t kBaseY = 2048;

			for (int32_t i = 0; i < kTestCount; ++i)
			{
				uint32_t test_id = SCSim::kInvalidUnitId;
				test_id = SCSim_Debug_CreateUnit(sc_sim_ctx_, SCSim::UnitType::TerranWraith, SCSim::Player::_2, kBaseX, kBaseY);
				CHECK_F(test_id != SCSim::kInvalidUnitId, "SCSim_Debug_CreateUnit failed: {}", SCSim_GetLastError());
			}
		}
#endif //SPAWN_WRAITH

#if SPAWN_DARK_TEMPLAR
		{
			constexpr int32_t kTestCount = 10;
			constexpr int32_t kBaseX = 2048;
			constexpr int32_t kBaseY = 2048;

			std::vector<uint32_t> dt_ids;
			dt_ids.reserve(kTestCount);
			for (int32_t i = 0; i < kTestCount; ++i)
			{
				uint32_t test_id = SCSim::kInvalidUnitId;
				test_id = SCSim_Debug_CreateUnit(sc_sim_ctx_, SCSim::UnitType::ProtossDarkTemplar, SCSim::Player::_2, kBaseX, kBaseY);
				CHECK_F(test_id != SCSim::kInvalidUnitId, "SCSim_Debug_CreateUnit failed: {}", SCSim_GetLastError());
				dt_ids.push_back(test_id);
			}
		}
#endif //SPAWN_DARK_TEMPLAR

#if SPAWN_ULTRALISK
		{	// 울트라리스크
			constexpr int32_t kTestCount = 10;
			constexpr int32_t kBaseX = 2048;
			constexpr int32_t kBaseY = 2048;

			for (int32_t i = 0; i < kTestCount; ++i)
			{
				uint32_t test_id = SCSim::kInvalidUnitId;
				constexpr int32_t kSpacingX = 8;
				test_id = SCSim_Debug_CreateUnit(sc_sim_ctx_, SCSim::UnitType::ZergUltralisk, SCSim::Player::_1, kBaseX + i * kSpacingX, kBaseY);
				CHECK_F(test_id != SCSim::kInvalidUnitId, "SCSim_Debug_CreateUnit failed: {}", SCSim_GetLastError());
			}
		}
#endif //SPAWN_ULTRALISK

#if SPAWN_ZERGLING
		{
			constexpr int32_t kTestCount = 30;
			constexpr int32_t kBaseX = 2048;
			constexpr int32_t kBaseY = 2048;

			for (int32_t i = 0; i < kTestCount; ++i)
			{
				uint32_t test_id = SCSim::kInvalidUnitId;
				constexpr int32_t kSpacingX = 8;
				test_id = SCSim_Debug_CreateUnit(sc_sim_ctx_, SCSim::UnitType::ZergZergling, SCSim::Player::_1, kBaseX + i * kSpacingX, kBaseY);
				CHECK_F(test_id != SCSim::kInvalidUnitId, "SCSim_Debug_CreateUnit failed: {}", SCSim_GetLastError());
			}
		}
#endif //SPAWN_ZERGLING


		//{	// [테스트] EMP Shockwave (E 키)
		//	GameObject* emp_test_obj = AddGameObject<GameObject>();
		//	emp_test_obj->SetName("EmpTest");
		//	emp_test_obj->AddComponent("EmpTestScript");
		//}

		{	// [테스트] 프로토스 건설 → WarpTexture / WarpFlash 확인 (B 키): 11시 방향
			GameObject* build_test_obj = AddGameObject<GameObject>();
			build_test_obj->SetName("BuildTest");
			build_test_obj->AddComponent("BuildTestScript");
		}

		{	// [테스트] 테란 커맨드센터 건설(V 키) → LiftOff / Land 확인 (L 키): 1시 방향
			GameObject* liftoff_test_obj = AddGameObject<GameObject>();
			liftoff_test_obj->SetName("LiftoffTest");
			liftoff_test_obj->AddComponent("LiftoffTestScript");
		}

		{	// [테스트] 저그 해처리 건설 (H키): 5시 방향
			GameObject* hatchery_test_obj = AddGameObject<GameObject>();
			hatchery_test_obj->SetName("HatcheryTest");
			hatchery_test_obj->AddComponent("HatcheryTestScript");
		}

		int32_t cur_frame = SCSim_GetCurrentFrame(sc_sim_ctx_);
	
#endif // TEST_REPLAY
	}

	void MainGameScene::OnActivate()
	{
		using namespace engine;

		Super::OnActivate();

		// ===== Render Targets =====
		RenderTargetPool& rt_pool = RenderManager::GetInst().GetRenderTargetPool();

		ColorTargetDesc wpe_color_desc = {};
		wpe_color_desc.create_srv = true;
		wpe_color_desc.create_uav = true;
		wpe_color_desc.format = DXGI_FORMAT_R32_UINT;
		wpe_color_desc.size = RenderTargetSize{ .base = RenderTargetSizeBase::Fixed, .width = (uint32_t)sc::kResolutionWidth, .height = (uint32_t)sc::kResolutionHeight, .scale = 1.0f };

		std::shared_ptr<RenderTarget> sc_rt = rt_pool.AcquireColor("ScWpeRenderTarget", wpe_color_desc);
		std::shared_ptr<RenderTarget> sc_wpe_mirror = rt_pool.AcquireColor("ScWpeMirror", wpe_color_desc);

		DepthTargetDesc wpe_depth_desc = {};
		wpe_depth_desc.format = DXGI_FORMAT_D32_FLOAT;
		wpe_depth_desc.size = RenderTargetSize{ .base = RenderTargetSizeBase::Fixed, .width = (uint32_t)sc::kResolutionWidth, .height = (uint32_t)sc::kResolutionHeight, .scale = 1.0f };

		std::shared_ptr<DepthStencilTarget> sc_dst = rt_pool.AcquireDepth("ScWpeDepthTarget", wpe_depth_desc);

		std::shared_ptr<RenderTargetGroup> sc_wpe_rtg = EntityManager::CreateEntity<RenderTargetGroup>();
		sc_wpe_rtg->SetRenderTargets({ sc_rt, });
		sc_wpe_rtg->SetDepthStencilTarget(sc_dst);

		ColorTargetDesc color_desc = {};
		color_desc.create_srv = true;
		color_desc.create_uav = false;
		color_desc.format = DXGI_FORMAT_R8G8B8A8_UNORM;
		color_desc.size = RenderTargetSize{ .base = RenderTargetSizeBase::Fixed, .width = (uint32_t)sc::kResolutionWidth, .height = (uint32_t)sc::kResolutionHeight, .scale = 1.0f };

		DepthTargetDesc color_depth_desc = {};
		color_depth_desc.format = DXGI_FORMAT_D24_UNORM_S8_UINT;
		color_depth_desc.size = RenderTargetSize{ .base = RenderTargetSizeBase::Fixed, .width = (uint32_t)sc::kResolutionWidth, .height = (uint32_t)sc::kResolutionHeight, .scale = 1.0f };

		std::shared_ptr<RenderTargetGroup> sc_color_rtg = EntityManager::CreateEntity<RenderTargetGroup>();
		sc_color_rtg->SetRenderTargets({ rt_pool.AcquireColor("ScColorRenderTarget", color_desc), });
		sc_color_rtg->SetDepthStencilTarget(rt_pool.AcquireDepth("ScColorDepthTarget", color_depth_desc));

		// ===== Render Passes =====
		RenderManager& render_manager = RenderManager::GetInst();

		// SC Opaque Pass
		ClearSettings opaque_clear_setting = {};
		opaque_clear_setting.flags = ClearTarget::Color | ClearTarget::DepthStencil;
		opaque_clear_setting.depth = 0.0f; // 0으로 클리어(Greater equal 사용)
		opaque_clear_setting.color = { 0.0f, 0.0f, 0.0f, 0.0f };
		opaque_clear_setting.stencil = 0;

		std::unique_ptr<MeshRenderPass> sc_opaque = EntityManager::CreateEntity<MeshRenderPass>(kSCOpaquePassID, MeshRenderPass::SortPolicy::State);
		sc_opaque->SetOutputTargetOverride(sc_wpe_rtg, opaque_clear_setting);
		render_manager.RegisterRenderPass(std::move(sc_opaque));

		// SC Effect Pass
		std::unique_ptr<SCEffectPass> sc_effect_pass = EntityManager::CreateEntity<SCEffectPass>(kSCEffectPassID, MeshRenderPass::SortPolicy::Custom);
		sc_effect_pass->SetWPETargets(sc_rt, sc_dst, sc_wpe_mirror);
		render_manager.RegisterRenderPass(std::move(sc_effect_pass));

		// SC Blit Pass
		std::unique_ptr<BlitPass> sc_blit = EntityManager::CreateEntity<BlitPass>(kScBlitPass);
		sc_blit->SetInputTexture(sc_rt);
		sc_blit->SetPixelShader(ResourceManager::GetInst().LoadUncached<PixelShader>("Shader/ScBlit_PS.cso"));
		render_manager.RegisterRenderPass(std::move(sc_blit));

		// ===== View =====
		ClearSettings color_rtg_clear_setting = {};
		color_rtg_clear_setting.flags = ClearTarget::Color | ClearTarget::DepthStencil;
		color_rtg_clear_setting.depth = 1.0f;
		color_rtg_clear_setting.color = { 0.0f, 0.0f, 0.0f, 1.0f };
		color_rtg_clear_setting.stencil = 0;

		SetMainRenderTarget(sc_color_rtg);
		SetMainViewClearSettings(color_rtg_clear_setting);
		SetRenderPassOrder({ kSCOpaquePassID, sc::kSCEffectPassID, kScBlitPass, render_pass::ID::UI, render_pass::ID::Present });

		// ===== Per Frame Binding =====
		render_manager.GetPerFrameBindingTable().AddConstantBuffer(ShaderStage::Vertex | ShaderStage::Pixel, REG_B_SC_COMMON_INFO, sc_common_info_buffer_);

		// TODO: 마우스 커서 Clip 켜기
		
	}

	void MainGameScene::OnFrameStart()
	{
		Super::OnFrameStart();

		//DEBUG_LOG("SC Frame Counter: {}", SCSim_GetCurrentFrame(sc_sim_ctx_));

		if (engine::InputManager::GetInst().GetKeyDown(engine::KeyCode::kF9))
		{
			engine::SceneManager::GetInst().ChangeScene("SceneTransitionTestScene");
			return;
		}

		if (is_map_loaded_ == false)
		{
			static bool s_first = false;
			if (!s_first)
			{
				DEBUG_LOG("Map is not loaded yet. Skipping Update Logic.");
				s_first = true;
			}
			return;
		}

		ASSERT(sc_sim_ctx_ != nullptr);
		acc_delta_time_ += engine::TimeManager::GetInst().GetDeltaTime();

		while (acc_delta_time_ >= sc::kFrameTime)
		{
			// 한 프레임에 여러 틱이 진행될 수 있으므로 틱마다 검사
			if (IsReplayFinished())
			{
				acc_delta_time_ = 0.0f;
				break;
			}
#ifndef NDEBUG
			for (uint32_t i = static_cast<uint32_t>(SCSim::Player::_1); i < SCSim::kMaxActionPlayers; ++i)
			{
				const uint32_t order_count = SCSim_Debug_GetCommandQueueCount(sc_sim_ctx_, static_cast<SCSim::Player>(i));

				ASSERT(order_count != SCSim::kInvalidSize);

				if (0 < order_count)
				{
					LOG("Player {} has queued command(s) - count: {}", i, order_count);
				}
			}
#endif // NDEBUG

			acc_delta_time_ -= sc::kFrameTime;
			bool result = SCSim_NextFrame(sc_sim_ctx_);
			CHECK_F(result, "Failed to advance simulation to the next frame: {}", SCSim_GetLastError());

			is_minimap_dirty_ = true;
		}

		// Common Info Buffer Update
		SCCommonInfoCB info = {};
		info.view_origin = { 0, 0 };
		info.view_size = { sc::kResolutionWidth, sc::kResolutionHeight };
		sc_common_info_buffer_->Upload(engine::GraphicsDevice::GetInst().GetContext(), info);

		const SCSim::PlayerData* player_data = {};
		int32_t player_count = SCSim_GetPlayers(sc_sim_ctx_, &player_data);
		CHECK_F(player_count >= 0, "Failed to get players: {}", SCSim_GetLastError());
		CHECK(player_count <= player_data_.size());
		std::copy(player_data, player_data + player_count, player_data_.begin());

		// 유닛 Sync는 매 프레임 진행
		SyncUnits();
		SyncSprites();
		SyncMegatileStates();

		UpdatePlayerInput();

		hud_system_.Draw(player_data_[static_cast<size_t>(local_player_)]);
	}
	void MainGameScene::OnShutdown()
	{
		Super::OnShutdown();

		engine::RenderManager::GetInst().GetPerFrameBindingTable().RemoveConstantBuffer(REG_B_SC_COMMON_INFO);
	}

	bool MainGameScene::LoadMap(const std::filesystem::path& map_path, bool create_map_units)
	{
		// SCSimulator Load
		if (!SCSim_LoadMap(sc_sim_ctx_, map_path.string().c_str(), create_map_units))
		{
			ERR_MSG("Failed to load map: {}", SCSim_GetLastError());
			return false;
		}

		SCMapLoader& map_loader = SCResourceManager::GetInst().GetMapLoader();
		return SetupLoadedMap(map_loader.LoadSCMap(map_path));
	}

	bool MainGameScene::LoadReplay(const std::filesystem::path& replay_path)
	{
		if (!SCSim_LoadReplay(sc_sim_ctx_, replay_path.string().c_str()))
		{
			ERR_MSG("Failed to load replay: {}", SCSim_GetLastError());
			return false;
		}

		SCSim::ReplayInfo replay_info = {};
		const uint8_t* chk_data = nullptr;
		uint32_t chk_size = 0;
		if (!SCSim_GetReplayInfo(sc_sim_ctx_, &replay_info) || !SCSim_GetReplayMapData(sc_sim_ctx_, &chk_data, &chk_size))
		{
			ERR_MSG("Failed to get replay data: {}", SCSim_GetLastError());
			return false;
		}

		// 시점: 첫 번째 사람 슬롯. 관전자도 사람으로 기록되므로 나중에 전환 기능이 필요
		const SCSim::PlayerData* players = nullptr;
		const int32_t player_count = SCSim_GetPlayers(sc_sim_ctx_, &players);
		CHECK_F(player_count >= SCSim::kMaxActionPlayers, "SCSim_GetPlayers failed: {}", SCSim_GetLastError());
		for (int32_t i = 0; i < SCSim::kMaxActionPlayers; ++i)
		{
			if (players[i].controller == static_cast<int32_t>(SCSim::PlayerController::Occupied))
			{
				local_player_ = static_cast<SCSim::Player>(i);
				break;
			}
		}

		is_replay_ = true;
		replay_end_frame_ = replay_info.end_frame;

		SCMapLoader& map_loader = SCResourceManager::GetInst().GetMapLoader();
		return SetupLoadedMap(map_loader.LoadSCMapFromChk(std::span(chk_data, static_cast<size_t>(chk_size))));
	}

	bool MainGameScene::SetupLoadedMap(std::unique_ptr<SCMap> sc_map)
	{
		using namespace engine;

		if (sc_map == nullptr)
		{
			ERR_MSG("Failed to create SCMap.");
			return false;
		}

		// SpriteTypeData(불변값이므로 1회만 시행)
		const SCSim::SpriteTypeData* types = nullptr;
		const int32_t type_count = SCSim_GetSpriteTypes(sc_sim_ctx_, &types);
		CHECK_F(type_count >= 0, "SCSim_GetSpriteTypes failed: {}", SCSim_GetLastError());
		sprite_types_ = std::span(types, static_cast<size_t>(type_count));

		// UnitTypeData(맵 로드 후 불변이므로 1회만 시행)
		const SCSim::UnitTypeData* unit_types = nullptr;
		const int32_t unit_type_count = SCSim_GetUnitTypes(sc_sim_ctx_, &unit_types);
		CHECK_F(unit_type_count >= 0, "SCSim_GetUnitTypes failed: {}", SCSim_GetLastError());
		unit_types_ = std::span(unit_types, static_cast<size_t>(unit_type_count));

		GameObject* map_obj = AddGameObject<GameObject>();
		SCMapRenderer* map_rdr = map_obj->AddComponent<SCMapRenderer>();
		CHECK(map_rdr);

		hud_system_.GetMinimap().SetMap({ sc_map->map_width_megatile, sc_map->map_height_megatile },
			std::move(sc_map->minimap_terrain_colors), std::move(sc_map->minimap_creep_colors));
		is_minimap_dirty_ = true;

		map_rdr->SetSCMap(std::move(sc_map));
		map_renderer_ = map_rdr;

		CameraMoveScript* cam_script = camera_move_script_.get();
		ASSERT(cam_script);
		engine::AABB2D map_bounds = {};
		map_bounds.min = float2(0.0f, 0.0f);
		map_bounds.max = {
			static_cast<float>(map_rdr->GetMapWidthMegatile() * static_cast<int32_t>(kMegatilePixelSize)),
			static_cast<float>(map_rdr->GetMapHeightMegatile() * static_cast<int32_t>(kMegatilePixelSize))
		};
		CHECK(map_bounds.IsValid());
		cam_script->SetClampBounds(map_bounds);

		is_map_loaded_ = true;
		return true;
	}

	bool MainGameScene::IsReplayFinished() const
	{
		return is_replay_ && SCSim_GetCurrentFrame(sc_sim_ctx_) >= replay_end_frame_;
	}

	const SCSim::UnitData* MainGameScene::GetUnitData(uint32_t unit_id) const
	{
		if (!is_map_loaded_) { return nullptr; }

		const UnitSlot* unit_slot = FindAliveUnitSlot(unit_id);
		if (unit_slot == nullptr) { return nullptr; }

		const SCUnitObj* unit_obj = unit_slot->object.get();
		if (unit_obj == nullptr) { return nullptr; }

		return &(unit_obj->GetSnapshot());
	}

	const UnitSlot* MainGameScene::FindAliveUnitSlot(uint32_t unit_id) const
	{
		const uint32_t slot_idx = SCSim::UnitIdToIndex(unit_id);
		if (slot_idx == SCSim::kInvalidUnitIndex) { return nullptr; }

		const UnitSlot& slot = unit_slots_[slot_idx];
		if (slot.id != unit_id || slot.serial != unit_sync_serial_) { return nullptr; }

		return &slot;
	}

	void MainGameScene::SyncUnits()
	{
		using namespace engine;

		// 스냅샷은 이 함수 안에서만 사용 (내용은 다음 NextFrame / GetUnits 호출 전까지 유효)
		const SCSim::UnitData* units = nullptr;
		const int32_t count = SCSim_GetUnits(sc_sim_ctx_, &units);
		CHECK_F(count >= 0, "SCSim_GetUnits failed: {}", SCSim_GetLastError());
		const std::span unit_snapshots(units, static_cast<size_t>(count));

		++unit_sync_serial_;

		const uint32_t local_bit = 1u << static_cast<uint32_t>(local_player_);

		for (const SCSim::UnitData& snapshot : unit_snapshots)
		{
			// unit id -> slot index
			const uint32_t slot_idx = SCSim::UnitIdToIndex(snapshot.id);
			ASSERT(slot_idx != SCSim::kInvalidUnitIndex);
			if (slot_idx == SCSim::kInvalidUnitIndex) { continue; }

			UnitSlot& slot = unit_slots_[slot_idx];

			// 없으면 새로 생성(동적 할당)
			SCUnitObj* unit_obj = slot.object.get();
			const bool already_exists = (unit_obj != nullptr);
			if (!already_exists)
			{
				unit_obj = AddGameObject<SCUnitObj>();
				ASSERT(unit_obj);
				slot.object = unit_obj;
			}

			// 세대 변경 = 새 유닛이 슬롯을 재사용 (처음 생성 시에도 slot.id == 0이라 여기로 들어옴)
			// 유닛 상태가 추가되면 리셋은 여기서 호출할 것. OnEnable은 세대 변경 신호가 아님
			// (한 프레임에 여러 틱이 돌면 사망 → 재사용이 Disable 없이 일어날 수 있음)
			if (slot.id != snapshot.id)
			{
				slot.id = snapshot.id;

#ifndef NDEBUG
				if (already_exists)
				{
					DEBUG_LOG("SyncUnits: Reusing existing unit object for id={}, frame={}", snapshot.id, SCSim_GetCurrentFrame(sc_sim_ctx_));
				}
#endif //NDEBUG
			}

			slot.serial = unit_sync_serial_;
			unit_obj->SetSnapshot(snapshot);

			// Active = 살아 있음. 숨김 여부는 snapshot.sprite_flags로 필요한 쪽이 판단
			unit_obj->SetActive(true);

			// 로컬 플레이어 기준 미탐지 적 클로킹 유닛 마킹 (SyncSprites에서 unit_sync_serial_과 비교)
			const bool is_other = (snapshot.owner != static_cast<int32_t>(local_player_));
			const bool is_cloaked = (snapshot.status_flags & (SCSim::UnitStatusFlags::Cloaked | SCSim::UnitStatusFlags::RequiresDetector)) != 0;
			const bool is_undetected = (snapshot.detected_flags & local_bit) == 0;

			if (is_other && is_cloaked && is_undetected)
			{
				ASSERT(snapshot.sprite_index < sprite_slots_.size());
				sprite_slots_[snapshot.sprite_index].undetected_unit_serial = unit_sync_serial_;
			}
		}

		// 이번 싱크에서 못 본 슬롯 = 사망 → 비활성화 (오브젝트는 재사용)
		for (UnitSlot& slot : unit_slots_)
		{
			if (slot.serial != unit_sync_serial_)
			{
				if (SCUnitObj* obj = slot.object.get())
				{
					obj->SetActive(false);
				}
			}
		}
	}

	void MainGameScene::SyncSprites()
	{
		++sprite_sync_serial_;

		// 스냅샷은 이 함수 안에서만 사용 (내용은 다음 NextFrame / GetSprites 호출 전까지 유효)
		SCSim::SpriteSnapshot snapshot = {};
		const bool got_sprites = SCSim_GetSprites(sc_sim_ctx_, &snapshot);
		CHECK_F(got_sprites, "SCSim_GetSprites failed: {}", SCSim_GetLastError());

		const std::span sprite_snapshots(snapshot.sprites, static_cast<size_t>(snapshot.sprite_count));
		const std::span image_snapshots(snapshot.images, static_cast<size_t>(snapshot.image_count));

		const uint32_t* selection = nullptr;
		int32_t selected = SCSim_GetSelection(sc_sim_ctx_, local_player_, &selection);
		CHECK_F(0 <= selected, "SCSim_GetSelection failed: {}", SCSim_GetLastError());

		// 현재 선택된 스프라이트에 마킹해 두기
		for (int32_t i = 0; i < selected; ++i)
		{
			const uint32_t unit_id = selection[i];
			ASSERT(unit_id != SCSim::kInvalidUnitId);

			const UnitSlot* unit_slot = FindAliveUnitSlot(unit_id);
			if (unit_slot == nullptr)
			{
				DEBUG_LOG("Unit Sync 맞춰지지 않음: unit_id={}", unit_id);
				continue;
			}

			SCUnitObj* unit_obj = unit_slot->object.get();
			ASSERT(unit_obj != nullptr); // SyncUnits 이후이므로 반드시 있어야 함

			const SCSim::UnitData& unit_data = unit_obj->GetSnapshot();

			ASSERT(unit_data.sprite_index < sprite_slots_.size());

			// Serial로 마킹, unit id도 기록(차후 Status Bar 렌더링에 필요한 Vital 데이터 찾는 데 필요)
			SpriteSlot& sprt_slot = sprite_slots_[unit_data.sprite_index];
			sprt_slot.selected_serial = sprite_sync_serial_;
			sprt_slot.selected_slot = static_cast<uint32_t>(i);	// 선택 순서

			// Unit ID만 기록, Serial은 아래에서 설정됨
			SelectionSlot& circle_slot = selection_pool_[i];
			circle_slot.unit_id = unit_id;
		}

		// 보이는 스프라이트를 원작 그리기 순서로 정렬
		uint32_t visible_count = 0;
		for (size_t i = 0; i < sprite_snapshots.size(); ++i)
		{
			const SCSim::SpriteData& sprt_data = sprite_snapshots[i];

			// 숨김 스프라이트는 serial을 갱신하지 않음 → 아래 정리 루프에서 스프라이트/이미지 모두 비활성화
			if ((sprt_data.flags & SCSim::SpriteFlags::Hidden) != 0)
			{
				continue;
			}

			ASSERT(visible_count < sprite_sort_buffer_.size());

			// index를 정렬 조건에 추가해서 동점 제거
			sprite_sort_buffer_[visible_count] = (static_cast<uint64_t>(MakeSortKey(sprt_data)) << 32) | static_cast<uint32_t>(i);
			++visible_count;
		}
		std::sort(sprite_sort_buffer_.begin(), sprite_sort_buffer_.begin() + visible_count);


		// 정렬 순서대로 처리. 루프 카운터가 곧 rank (먼저 = 아래)
		for (uint32_t rank = 0; rank < visible_count; ++rank)
		{
			const uint32_t snapshot_idx = static_cast<uint32_t>(sprite_sort_buffer_[rank] & 0xFFFFFFFFull);
			const SCSim::SpriteData& sprt_data = sprite_snapshots[snapshot_idx];

			ASSERT(sprt_data.index < sprite_slots_.size());
			ASSERT(sprt_data.owner >= 0 && static_cast<size_t>(sprt_data.owner) < player_data_.size());

			SpriteSlot& sprt_slot = sprite_slots_[sprt_data.index];	// 슬롯 번호로 조회 (sparse)

			const uint32_t player_color_idx = static_cast<uint32_t>(player_data_[sprt_data.owner].color);

			SCSpriteObj* sprt_obj = sprt_slot.object.get();
			if (sprt_obj == nullptr)
			{
				sprt_obj = AddGameObject<SCSpriteObj>();
				ASSERT(sprt_obj);
				sprt_slot.object = sprt_obj;
			}
			sprt_obj->ApplySnapshot(sprt_data);
			sprt_slot.serial = sprite_sync_serial_;
			sprt_obj->SetActive(true);

			// Sprite는 Image 배열의 Subspan을 소유한다.(사이즈 검사)
			ASSERT(sprt_data.first_image + sprt_data.image_count <= static_cast<uint32_t>(image_snapshots.size()));

			// 첫 그림자 직후, 본체 사이에 원을 끼워 넣어야 함 -> pending_circle = true로 마킹해 두고, 그림자가 아닌 이미지를 처음으로 만나면 끼워 넣고 off
			const bool is_selected = (sprt_slot.selected_serial == sprite_sync_serial_);
			bool circle_pending = is_selected;		// 아직 원을 끼우지 않음
			uint32_t circle_depth_key = 0;
			bool has_circle = false;

			uint32_t order = 0;

			// Subspan을 만들고, 역방향으로 순회
			// 아래 → 위 (OpenBW draw_sprite의 reverse(sprite->images)와 같은 방향)
			for (const SCSim::ImageData& img_data : (image_snapshots.subspan(sprt_data.first_image, sprt_data.image_count) | std::views::reverse))
			{
				if ((img_data.flags & SCSim::ImageFlags::Hidden) != 0)
				{
					continue;
				}

				// 원작: 첫 비그림자 이미지 직전에 선택 원
				if (circle_pending && img_data.modifier != static_cast<int32_t>(SCSim::ImageModifier::Shadow))
				{
					// order ++로 중간에 끼운다
					circle_depth_key = MakeDepthKey(rank, order++);
					has_circle = true;
					circle_pending = false;
				}

				// 미탐지 시 Cloak 상태를 EnemyCloak로 변환 (원본은 SCImageObj, 변환값은 렌더러가 캐싱)
				int32_t resolved_modifier = img_data.modifier;
				if (sprt_slot.undetected_unit_serial == unit_sync_serial_)
				{
					switch (resolved_modifier)
					{
					case static_cast<int32_t>(SCSim::ImageModifier::Cloaking):
						resolved_modifier = static_cast<int32_t>(SCSim::ImageModifier::EnemyCloaking);
						break;
					case static_cast<int32_t>(SCSim::ImageModifier::Cloaked):
						resolved_modifier = static_cast<int32_t>(SCSim::ImageModifier::EnemyCloaked);
						break;
					case static_cast<int32_t>(SCSim::ImageModifier::Decloaking):
						resolved_modifier = static_cast<int32_t>(SCSim::ImageModifier::EnemyDecloaking);
						break;
					default:
						break;
					}
				}

				//이번 이미지 order
				const SCImageParam img_param = {
					.depth_key = MakeDepthKey(rank, order++),
					.player_color_idx = player_color_idx,
				};

				ASSERT(img_data.index < image_slots_.size());
				ImageSlot& img_slot = image_slots_[img_data.index];	// 슬롯 번호로 조회 (sparse)

				SCImageObj* img_obj = img_slot.object.get();
				if (img_obj == nullptr)
				{
					img_obj = AddGameObject<SCImageObj>();
					ASSERT(img_obj);
					img_slot.object = img_obj;
					img_slot.sprite_index = SCSim::kInvalidSpriteIndex;	// 아래에서 반드시 SetParent
				}

				if (img_slot.sprite_index != img_data.sprite_index)
				{
					img_slot.sprite_index = img_data.sprite_index;
					img_obj->GetTransform()->SetParent(sprt_obj->GetTransform());
				}

				// 매 프레임 바뀌기 때문에 ApplySnapshot을 항상 호출해줘야 함
				img_obj->ApplySnapshot(img_data, img_param, resolved_modifier);
				img_slot.serial = sprite_sync_serial_;
				img_obj->SetActive(true);
			}
			const uint32_t hp_bar_order = order++;	// 체력 바는 스프라이트 최전방에 그린다

			
			// 선택 원: is_selected && has_circle일 때만 (전부 그림자·숨김이면 원작도 원을 안 그림)
			// 체력 바: is_selected && 무적 아님 && Vital 데이터 있음
			if (is_selected)
			{
				ASSERT(sprt_slot.selected_slot < selection_pool_.size());
				SelectionSlot& sel = selection_pool_[sprt_slot.selected_slot];

				ASSERT(0 <= sprt_data.sprite_type && static_cast<size_t>(sprt_data.sprite_type) < sprite_types_.size());
				const SCSim::SpriteTypeData& sprt_type_data = sprite_types_[sprt_data.sprite_type];

				if (has_circle)
				{
					// 없을 시 생성
					SCSelectionCircleObj* sel_obj = sel.circle_obj.get();
					if (sel_obj == nullptr)
					{
						sel_obj = AddGameObject<SCSelectionCircleObj>();
						sel.circle_obj = sel_obj;
					}

					ASSERT(sel_obj);

#ifndef NDEBUG
					if (sel_obj->GetTransform()->GetParent() != sprt_obj->GetTransform())
					{
						DEBUG_LOG("SelectionCircle: 다른 부모로 SetParent 설정됨");
					}
#endif

					// 선택 순서가 바뀌면 같은 풀 슬롯이 다른 스프라이트를 맡음 (같은 부모면 SetParent가 no-op)
					sel_obj->GetTransform()->SetParent(sprt_obj->GetTransform());

					// 맨 마지막에 enum 상수를 넣어 그룹별 색상 확인 가능
					sel_obj->ApplySelection(sprt_type_data, circle_depth_key, GetSelectionColorGroup(sprt_data.owner, local_player_, player_data_[static_cast<size_t>(local_player_)]));

					sel_obj->SetActive(true);
					sel.circle_drawn_serial = sprite_sync_serial_;
				}

				const UnitSlot* unit_slot = FindAliveUnitSlot(sel.unit_id);
				if (unit_slot != nullptr)
				{
					SCUnitObj* unit_obj = unit_slot->object.get();
					ASSERT(unit_obj != nullptr);

					const SCSim::UnitData& unit_data = unit_obj->GetSnapshot();
					
					// 무적이 아닐 때만 HP Bar 렌더링
					if ((unit_data.status_flags & SCSim::UnitStatusFlags::Invincible) == 0)
					{
						SCSim::UnitVitals unit_vitals = {};
						bool get_vital_ok = SCSim_GetUnitVitals(sc_sim_ctx_, unit_data.id, &unit_vitals);

						if (get_vital_ok)
						{
							SCHpBarObj* hp_obj = sel.hp_bar_obj.get();
							if (hp_obj == nullptr)
							{
								hp_obj = AddGameObject<SCHpBarObj>();
								sel.hp_bar_obj = hp_obj;
							}
							ASSERT(hp_obj);

#ifndef NDEBUG
							if (hp_obj->GetTransform()->GetParent() != sprt_obj->GetTransform())
							{
								DEBUG_LOG("HpBar: 다른 부모로 SetParent 설정됨");
							}
#endif

							hp_obj->GetTransform()->SetParent(sprt_obj->GetTransform());

							hp_obj->ApplyHpBar(
								{
									.depth_key = MakeDepthKey(rank, hp_bar_order),
									.sprite_type_data = sprt_type_data,
									.unit_data = unit_data,
									.vitals = unit_vitals,
								}
								);

							hp_obj->SetActive(true);
							sel.hp_bar_drawn_serial = sprite_sync_serial_;
						}
						else
						{
							DEBUG_LOG("Failed to get unit vitals for unit_id={}: {}", unit_data.id, SCSim_GetLastError());
						}
					}
				}
			}
		}

		// 이번 싱크에서 못 본 슬롯 비활성화 (슬롯 배열 전체)
		for (SpriteSlot& slot : sprite_slots_)
		{
			if (slot.serial != sprite_sync_serial_)
			{
				if (SCSpriteObj* obj = slot.object.get())
				{
					obj->SetActive(false);
				}
			}
		}

		for (ImageSlot& slot : image_slots_)
		{
			if (slot.serial != sprite_sync_serial_)
			{
				if (SCImageObj* obj = slot.object.get())
				{
					obj->SetActive(false);
				}
			}
		}

		for (SelectionSlot& slot : selection_pool_)
		{
			if (slot.circle_drawn_serial != sprite_sync_serial_)
			{
				if (SCSelectionCircleObj* obj = slot.circle_obj.get())
				{
					obj->SetActive(false);
				}
			}

			if (slot.hp_bar_drawn_serial != sprite_sync_serial_)
			{
				if (SCHpBarObj* obj = slot.hp_bar_obj.get())
				{
					obj->SetActive(false);
				}
			}
		}
	}
	void MainGameScene::SyncMegatileStates()
	{
		SCMapRenderer* renderer = map_renderer_.get();
		if (renderer == nullptr)
		{
			return;
		}

		const SCSim::MegatileState* megatiles = nullptr;
		uint32_t map_width_megatile = 0;
		uint32_t map_height_megatile = 0;
		const bool got = SCSim_GetMegatileStates(sc_sim_ctx_, &megatiles, &map_width_megatile, &map_height_megatile);
		CHECK_F(got, "SCSim_GetMegatileStates failed: {}", SCSim_GetLastError());

		const bool uploaded = renderer->ApplyMegatileSnapshot(megatiles, map_width_megatile, map_height_megatile);
		CHECK_F(uploaded, "Failed to upload tile snapshot");

		if (is_minimap_dirty_)
		{
			const size_t megatile_count = static_cast<size_t>(map_width_megatile) * map_height_megatile;
			const bool composed = hud_system_.GetMinimap().Compose(std::span(megatiles, megatile_count));
			CHECK_F(composed, "Failed to compose minimap");
			is_minimap_dirty_ = false;
		}
	}
	void MainGameScene::UpdatePlayerInput()
	{
		// 재생 중 입력은 원본과의 일치를 깨므로 받지 않음. 카메라 이동은 CameraMoveScript가 따로 처리
		if (is_replay_) { return; }

		CameraMoveScript* cam_script = camera_move_script_.get();
		ASSERT(cam_script != nullptr);

		PlayerInputFrame input_frame = {};

		int2 mouse_screen = CameraMoveScript::WindowToScreen(engine::InputManager::GetInst().GetMousePos());
		const bool is_over_ui = hud_system_.IsOverUI(mouse_screen);

#ifndef NDEBUG
		static bool s_over_ui = false;
		if (s_over_ui != is_over_ui)
		{
			LOG("Mouse over HUD: {}", is_over_ui);
		}
		s_over_ui = is_over_ui;
#endif //NDEBUG

		// 원작: 드래그 중에는 마우스가 게임 영역 아래로 내려가지 않음
		if (selection_system_.IsDragging())
		{
			mouse_screen.y = std::min(mouse_screen.y, static_cast<int32_t>(kGameViewHeight) - 1);
		}
		input_frame.mouse_sc = cam_script->ScreenToSc(mouse_screen);

		// UI 위에서는 뒤의 유닛을 잡지 않고, 새로 누르는 입력도 게임에 전달하지 않음
		if (!is_over_ui)
		{
			const bool picked = SCSim_PickUnitAt(sc_sim_ctx_, local_player_,
				input_frame.mouse_sc.x, input_frame.mouse_sc.y, &input_frame.hover_unit_id);
			CHECK_F(picked, "SCSim_PickUnitAt failed: {}", SCSim_GetLastError());

			input_frame.left_down = engine::InputManager::GetInst().GetKeyDown(engine::KeyCode::kMouseLeft);
			input_frame.right_down = engine::InputManager::GetInst().GetKeyDown(engine::KeyCode::kMouseRight);
		}

		// 떼는 입력은 항상 전달. 게임에서 시작한 드래그를 UI 위에서 놓아도 끝나야 함
		input_frame.left_up = engine::InputManager::GetInst().GetKeyUp(engine::KeyCode::kMouseLeft);
		input_frame.shift = engine::InputManager::GetInst().GetKey(engine::KeyCode::kShift);

		selection_system_.Update(input_frame);

		const bool is_dragging = selection_system_.IsDragging();
		cam_script->SetMoveLocked(is_dragging);
		if (!is_dragging)
		{
			command_system_.Update(input_frame);
		}
	}
}

