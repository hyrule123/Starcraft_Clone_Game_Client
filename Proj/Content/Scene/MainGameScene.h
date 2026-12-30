#pragma once
#include <Engine/Game/Scene.h>

#include <array>
#include <span>

#include <Content/SCData/SCSelectionSystem.h>
#include <Content/SCData/SCCommandSystem.h>
#include <Content/SCData/SCHudSystem.h>

#include <SCSimulator/Include/SCSimulatorTypes.h>

namespace engine
{
	class ConstantBuffer;
    class Texture2DArray;
}

namespace sc
{
    class SCUnitObj;
    
    class SCSpriteObj;
    class SCImageObj;
    class SCSelectionCircleObj;
    class SCHpBarObj;

    class SCMapRenderer;
    struct SCMap;

    class CameraMoveScript;

    struct UnitSlot
    {
        // 현재는 SCUnitObj에 단순 데이터 캐싱만 해놓아서 그냥 여기에 바로 데이터를 써 놔도 되지만
		// 차후 확장을 위해 SCUnitObj를 유지
        engine::weak_handle_ptr<SCUnitObj> object = {};	// 슬롯이 처음 쓰일 때 생성, 이후 재사용
        uint32_t id = SCSim::kInvalidUnitId;			// 현재 슬롯을 쓰는 유닛 ID (세대 포함)
        uint32_t serial = 0;							// == unit_sync_serial_ 이면 살아 있음
    };

    struct SpriteSlot
    {
        engine::weak_handle_ptr<SCSpriteObj> object;	// 슬롯이 처음 쓰일 때 생성, 이후 계속 유지
        uint32_t serial = 0;				// 마지막으로 본 싱크 번호
        uint32_t selected_serial = 0;	    // == sprite_sync_serial_ 이면 선택됨
        uint32_t selected_slot = 0;		    // selected_serial이 유효할 때만 의미 있음 (Pool 인덱스)
        uint32_t undetected_unit_serial = 0;	// unit_sync_serial_ 기준 (SyncUnits에서 마킹)
    };

    struct ImageSlot
    {
        engine::weak_handle_ptr<SCImageObj> object;
        uint32_t serial = 0;
        uint32_t sprite_index = SCSim::kInvalidSpriteIndex;	// 현재 부모 스프라이트 슬롯 (재부모화 판정)
    };

    struct SelectionSlot
    {
		engine::weak_handle_ptr<SCSelectionCircleObj> circle_obj;
		engine::weak_handle_ptr<SCHpBarObj> hp_bar_obj;
        uint32_t unit_id = SCSim::kInvalidUnitId;				    // 마킹 단계에서 기록 (체력 바 Vitals 조회용)
        uint32_t circle_drawn_serial = 0;							// 실제로 원을 그린 싱크. 아니면 정리 루프에서 SetActive(false)
		uint32_t hp_bar_drawn_serial = 0;						    // 실제로 바를 그린 싱크. 아니면 정리 루프에서 SetActive(false)
    };

    class MainGameScene :
        public engine::Scene
    {
        ENTITY_INFO(MainGameScene, engine::Scene);
    public:
        MainGameScene();
        virtual ~MainGameScene() override;

        virtual void Init() override;
        virtual void OnActivate() override;

        virtual void OnFrameStart() override;

        virtual void OnShutdown() override;

		bool LoadMap(const std::filesystem::path& map_path, bool create_map_units);
        bool LoadReplay(const std::filesystem::path& replay_path);

        SCSim::Context* GetSCSimContext() const { return sc_sim_ctx_; }
    
        // 시스템용 조회 API
        // 살아 있는 유닛의 SCUnitObj 캐시 조회, 없으면 nullptr
        const SCSim::UnitData* GetUnitData(uint32_t unit_id) const;	

        SCSim::Player GetLocalPlayer() const { return local_player_; }

    private:
        void SyncUnits();
        void SyncSprites();
        void SyncMegatileStates();

        // LoadMap / LoadReplay 공통 마무리: 시뮬레이터 로드가 끝난 뒤 호출. 실패 시 false
        bool SetupLoadedMap(std::unique_ptr<SCMap> sc_map);

        bool IsReplayFinished() const;

        void UpdatePlayerInput();	// OnFrameStart 끝(싱크 이후)에서 호출

        // ID → 슬롯 디코딩 + 생존 확인(id·serial). 무효·사망·세대 불일치면 nullptr
        const UnitSlot* FindAliveUnitSlot(uint32_t unit_id) const;

    private:
        SCSim::Context* sc_sim_ctx_ = {};
        float acc_delta_time_ = {}; // for SCSimContext update

        bool is_map_loaded_ = {};
        // 리플레이 재생 중에는 선택·명령 입력을 받지 않음 (SCSim이 거부함)
        bool is_replay_ = {};
        int32_t replay_end_frame_ = 0;

        SCSelectionSystem selection_system_;
        SCCommandSystem command_system_;

#pragma region SNAPSHOTS
        // ===== 초기화 시 1회 =====
        // 소유자: SCSim::Context, 이 클래스와 수명을 같이 하므로 에러 위험 없음
        std::span<const SCSim::SpriteTypeData> sprite_types_ = {};

        std::span<const SCSim::UnitTypeData> unit_types_ = {};		// 첨자 = SCSim::UnitType
        // =======================
#pragma endregion SNAPSHOTS

        // 유닛 (슬롯 인덱스 = OpenBW unit_t::index)
        uint32_t unit_sync_serial_ = 0;
        std::array<UnitSlot, SCSim::kMaxUnits> unit_slots_ = {};

        // 스프라이트 이미지
        std::array<SpriteSlot, SCSim::kMaxSprites> sprite_slots_ = {};
        std::array<ImageSlot, SCSim::kMaxImages> image_slots_ = {};

        std::array<SCSim::PlayerData, static_cast<size_t>(SCSim::Player::kCount)> player_data_ = {};
        int32_t player_count_ = 0;

        // SyncSprites 정렬용: (정렬 키 << 32) | 스냅샷 위치
        std::array<uint64_t, SCSim::kMaxSprites> sprite_sort_buffer_ = {};

        uint32_t sprite_sync_serial_ = 0;

        // Selection
		std::array<SelectionSlot, SCSim::kMaxSelection> selection_pool_ = {};

        std::shared_ptr<engine::ConstantBuffer> sc_common_info_buffer_ = {};

        engine::weak_handle_ptr<SCMapRenderer> map_renderer_ = {};

        SCSim::Player local_player_ = {};

        // Camera
		engine::weak_handle_ptr<CameraMoveScript> camera_move_script_ = {};

        // UI(HUD)
        SCHudSystem hud_system_ = {};

        bool is_minimap_dirty_ = {};	// 맵 로드 직후 또는 틱이 진행됨 → 다음 싱크에서 미니맵을 다시 합성
    };
}