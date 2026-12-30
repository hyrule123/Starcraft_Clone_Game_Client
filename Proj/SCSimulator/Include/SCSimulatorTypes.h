#pragma once
#include <cstdint>
#include <type_traits>
#include <limits>

#include <SCSimulator/Include/SCSimulatorEnums.h>

namespace SCSim
{
	struct Context;	// Forward

	// OpenBW fixed_point의 경계용 표현. raw = 실제 값 * 2^FractionalBits
	template <int32_t FractionalBits>
	struct Fp
	{
		static_assert(0 < FractionalBits && FractionalBits < 31);

		int32_t raw;

		constexpr int32_t Floor() const
		{
			return raw >> FractionalBits;
		}
		constexpr int32_t Ceil() const
		{
			return (raw + ((1 << FractionalBits) - 1)) >> FractionalBits;
		}
	};
	using Fp1 = Fp<1>;	// 0.5 단위. 인구수
	using Fp8 = Fp<8>;	// 1/256 단위. 체력·실드·에너지
	static_assert(sizeof(Fp1) == sizeof(int32_t) && sizeof(Fp8) == sizeof(int32_t));
	static_assert(std::is_trivially_copyable_v<Fp1>&& std::is_standard_layout_v<Fp1>);
	static_assert(std::is_trivially_copyable_v<Fp8>&& std::is_standard_layout_v<Fp8>);

	// 경계 타입 규칙
	// - OpenBW size_t 인덱스(슬롯 번호·프레임 번호) → uint32_t. 축소는 DLL Fill 함수에서만 일어나며,
	//   값의 상한(컨테이너 크기, iscript 프레임 범위)은 DLL의 static_assert·assert로 보장
	//   (GPU 인스턴스 데이터가 32비트라 어차피 한 번은 축소가 필요 — 그 지점을 DLL 한 곳으로 모음)
	// - OpenBW int(게임 값: 플레이어 번호·색상·좌표 등) → int32_t
	// - 비트 플래그는 OpenBW int 필드를 uint32_t로 명시 변환(상수에 0x80000000이 있어 signed로 표현 불가)

	constexpr int32_t kMaxUnits = 1700;			// OpenBW units_container 상한
	constexpr int32_t kMaxMapMegatiles = 256;		// 1.16.1 맵 최대 크기(메가타일), OpenBW tile_region_index도 256x256 고정
	constexpr int32_t kMaxPlayerColors = 16;	// 1.16.1 플레이어 색상 수(tunit.pcx 16행)
	constexpr int32_t kMaxActionPlayers = 8;	// 명령 주체 수, OpenBW action_state::selection 크기
	constexpr int32_t kMaxSelection = 12;		// 동시 선택 상한(부대지정), OpenBW selection 원소 용량
	constexpr int32_t kMaxSprites = 2500;		// OpenBW sprites_container 상한
	constexpr int32_t kMaxImages = 5000;		// OpenBW images_container 상한
	constexpr int32_t kMaxSpriteTypes = 517;
	constexpr int32_t kMaxUnitTypes = static_cast<int32_t>(UnitType::kCount);	// units.dat 전체 개수 (228)

	constexpr uint32_t kInvalidSize = std::numeric_limits<uint32_t>::max();
	constexpr uint32_t kInvalidSpriteIndex = std::numeric_limits<uint32_t>::max();
	constexpr uint32_t kInvalidUnitId = 0;

	constexpr uint32_t kInvalidUnitIndex = std::numeric_limits<uint32_t>::max();
	// unit_id_32: 하위 11비트 = 슬롯 인덱스 + 1 (0 = 무효), 상위 = 세대
	// 결과는 OpenBW unit_t::index와 같음. 무효 ID거나 풀 범위를 벗어나면 kInvalidUnitIndex
	constexpr uint32_t UnitIdToIndex(uint32_t unit_id)
	{
		const uint32_t index_plus_one = unit_id & 0x7FFu;
		if (index_plus_one == 0)
		{
			return kInvalidUnitIndex;
		}

		const uint32_t index = index_plus_one - 1;
		if (index >= static_cast<uint32_t>(kMaxUnits))
		{
			return kInvalidUnitIndex;
		}
		return index;
	}

	// image_t::modifier (images.dat "draw function"). 비트 플래그가 아닌 단일 상태값.
	// 이름은 커뮤니티 명칭(PyMS 등) 기준, 괄호는 OpenBW 렌더러의 실제 처리
	enum class ImageModifier : int32_t
	{
		Normal = 0,
		NormalNoHallu = 1,   // 0과 동일하게 그림
		Cloaking = 2,   // 은폐 중 (trans50 + 밝기 선택)
		Cloaked = 3,   // 은폐 (trans50)
		Decloaking = 4,   // 은폐 해제 중 (2와 같은 그리기)
		EnemyCloaking = 5,   // OpenBW 렌더러 미지원
		EnemyCloaked = 6,   // OpenBW 렌더러 미지원
		EnemyDecloaking = 7,   // OpenBW 렌더러 미지원
		Distortion = 8,   // EMP 등 왜곡
		Remapping = 9,   // images.dat remapping LUT
		Shadow = 10,
		HpBar = 11,  // OpenBW 렌더러 미지원
		WarpTexture = 12,
		SelectionCircle = 13,  // OpenBW 렌더러 미지원
		PlayerColor = 14,  // 생성 시 data1 = owner. OpenBW 렌더러 미지원
		UpdateRect = 15,  // OpenBW 렌더러 미지원
		Hallucination = 16,  // OpenBW 렌더러 미지원
		WarpFlash = 17,
	};

	// sprite_t::flags 원본 비트 (1.16.1 배치). 아래에 없는 비트는 계약에 포함되지 않음
	// 0x8(selected)은 OpenBW에서 설정되지 않아 항상 0 — 선택 정보로 사용 금지
	namespace SpriteFlags
	{
		enum : uint32_t
		{
			None = 0,
			Turret = 0x10,
			Hidden = 0x20,
			Burrowed = 0x40,
			IscriptNoBrk = 0x80,	// iscript nobrkcodestart~end 구간 (애니메이션 중단 불가)
		};
	}

	struct SpriteData
	{
		int32_t  sprite_type;		// OpenBW SpriteTypes(int)와 같은 타입
		uint32_t index;				// sprite_t::index (슬롯 번호, 0도 유효)
		int32_t  owner;				// sprite_t::owner (0~11). 색상은 SCSim_GetPlayers로 조회
		int32_t  elevation_level;	// sprite_t::elevation_level
		int32_t  x;					// sprite_t::position
		int32_t  y;
		uint32_t first_image;		// SpriteSnapshot::images 내 시작 위치
		uint32_t image_count;		// OpenBW 목록 순서(앞 = 맨 위층)로 연속 배치. 숨김 이미지 포함
		uint32_t flags;				// SpriteFlags (sprite_t::flags 비트 그대로)
		uint32_t visibility_flags;	// sprite_t::visibility_flags 비트 그대로 (플레이어별, 1 = 해당 플레이어에게 보임)
	};
	static_assert(std::is_trivially_copyable_v<SpriteData>&& std::is_standard_layout_v<SpriteData>);

	struct SpriteTypeData
	{
		int32_t health_bar_size;
		int32_t selection_circle;		// Selection_Circle_22pixels 기준 오프셋
		int32_t selection_circle_vpos;
	};
	static_assert(std::is_trivially_copyable_v<SpriteTypeData> && std::is_standard_layout_v<SpriteTypeData>);
	
	// kImageTypeSelectionCircleBase + selection_circle
	constexpr int32_t kImageTypeSelectionCircleBase = 561;	// IMAGEID_Selection_Circle_22pixels. + selection_circle(0~9)
	constexpr int32_t kSelectionCircleSizeCount = 10;		// 22 ~ 224px

	// image_t::flags 원본 비트 (1.16.1 배치). 아래에 없는 비트는 계약에 포함되지 않음
	// 0x1(redraw)은 OpenBW에서 해제되지 않아 의미 없음 — 사용 금지
	namespace ImageFlags
	{
		enum : uint32_t
		{
			None = 0,
			HorizontallyFlipped = 0x2,
			YFrozen = 0x4,
			HasDirectionalFrames = 0x8,
			HasIscriptAnimations = 0x10,
			Clickable = 0x20,
			Hidden = 0x40,
			UsesSpecialOffset = 0x80,
		};
	}

	struct ImageData
	{
		uint32_t index;				// image_t::index (슬롯 번호, 0도 유효)
		uint32_t sprite_index;		// 소속 sprite_t::index
		int32_t image_type;		// image_type->id (images.dat 번호)
		uint32_t frame;				// image_t::frame_index
		int32_t  offset_x;			// image_t::offset (스프라이트 기준 로컬 좌표)
		int32_t  offset_y;
		int32_t  frozen_y_value;	// flags의 YFrozen가 켜졌을 때만 유효
		int32_t  modifier;			// image_t::modifier
		uint32_t flags;				// ImageFlags (image_t::flags 비트 그대로)
		int32_t  modifier_data1;	// image_t::modifier_data1 상태에 따른 색상 변화 플래그
	};
	static_assert(std::is_trivially_copyable_v<ImageData>&& std::is_standard_layout_v<ImageData>);

	// player_t::race 값 (OpenBW race_t). 종족별 배열의 첨자로도 사용
	enum class PlayerRace : int32_t
	{
		Zerg = 0,
		Terran = 1,
		Protoss = 2,
	};
	constexpr int32_t kRaceCount = 3;			// PlayerRace 개수. OpenBW supply_used / supply_available의 종족 축 크기

	struct PlayerData
	{
		int32_t color;			// player_t::color (LoadMap에서 0~15 보장)
		int32_t minerals;		// state::current_minerals
		int32_t gas;			// state::current_gas
		int32_t alliances[static_cast<size_t>(Player::kCount)];	// st.alliances[이 플레이어][상대] 원본 (AllianceState 값). 방향성 있음 — [a][b] != [b][a] 가능
		int32_t controller;		// player_t::controller 원본 (PlayerController 값). 게임 중 바뀔 수 있음(퇴장 등)
		int32_t race;			// player_t::race 원본. PlayerRace 밖의 값도 가능(5 = 종족 미정 등)하므로 첨자로 쓰기 전에 검사할 것
		Fp1 supply_used[kRaceCount];		// state::supply_used[이 플레이어] 원본 (첨자 = PlayerRace)
		Fp1 supply_available[kRaceCount];	// state::supply_available[이 플레이어] 원본 (첨자 = PlayerRace). 200 상한 미적용
	};
	static_assert(std::is_trivially_copyable_v<PlayerData> && std::is_standard_layout_v<PlayerData>);

	// player_t::controller 값 중 Content가 쓰는 것만 정의
	enum class PlayerController : int32_t
	{
		Computer = 1,
		Occupied = 2,	// 사람. 리플레이에서는 관전자 슬롯도 이 값일 수 있음
	};

	struct ReplayInfo
	{
		int32_t end_frame;		// SCSim_GetCurrentFrame이 이 값이 되면 재생 끝
	};
	static_assert(std::is_trivially_copyable_v<ReplayInfo>&& std::is_standard_layout_v<ReplayInfo>);

	// st.alliances 값 (OpenBW에는 enum 없음 — 트리거 조건 14/15/16의 해석을 따름)
	enum class AllianceState : int32_t
	{
		Enemy = 0,
		Allied = 1,			// 트리거 용어로는 "neutral" — 중립 플레이어(11)도 게임 시작 시 이 값
		AlliedVictory = 2,
	};

	struct SpriteSnapshot
	{
		const SpriteData* sprites;
		const ImageData* images;
		int32_t sprite_count;
		int32_t image_count;
	};
	static_assert(std::is_trivially_copyable_v<SpriteSnapshot>&& std::is_standard_layout_v<SpriteSnapshot>);

	namespace UnitVitalsFlags
	{
		enum : uint32_t
		{
			None = 0,
			HasShield = 0x1,	// unit_type->has_shield
			HasEnergy = 0x2,	// ut_has_energy(u) (unit_type_t::flag_has_energy)
		};
	}
	struct UnitVitals
	{
		Fp8 hp;							// u->hp
		int32_t max_visible_hp;			// max_visible_hp(u)            — bwgame.h 821
		Fp8 shield;						// u->shield_points
		int32_t max_shield;				// u->unit_type->shield_points
		Fp8 energy;						// u->energy
		Fp8 max_energy;					// unit_max_energy(u)           — bwgame.h 12248, 업그레이드·영웅 반영
		int32_t remove_timer;			// u->remove_timer
		int32_t default_remove_timer;	// default_remove_timer(u)      — bwgame.h 3728
		uint32_t flags;			// 위 플래그
	};
	static_assert(std::is_trivially_copyable_v<UnitVitals>&& std::is_standard_layout_v<UnitVitals>);

	struct UnitData
	{
		uint32_t id;				// unit_id_32::raw_value
		UnitType unit_type;			// u->unit_type->id
		int32_t  x;					// unit_t::position
		int32_t  y;
		uint32_t sprite_index;		// u->sprite->index
		uint32_t status_flags;		// unit_t::status_flags 비트 그대로 (UnitStatusFlags)
		uint32_t sprite_flags;		// u->sprite->flags 비트 그대로 (SpriteFlags) — 숨김은 SpriteFlags::Hidden
		int32_t  owner;				// unit_t::owner (0~11)
		uint32_t detected_flags;	// unit_t::detected_flags 비트 그대로 (플레이어별 탐지 비트)
		// Cloaked 또는 RequiresDetector일 때만 의미 있음 — 그 외에는 갱신되지 않은 값일 수 있음
		// 미탐지 판정: (status_flags & (Cloaked | RequiresDetector)) && !(detected_flags & (1 << viewer))
	};
	static_assert(std::is_trivially_copyable_v<UnitData>&& std::is_standard_layout_v<UnitData>);

	// SCSim_GetSelectInfo 결과. 0 = 무효 ID(사망, 세대 불일치)
	namespace SelectInfoFlags
	{
		enum : uint32_t
		{
			None = 0,
			Valid = 0x1,			// 살아 있는 유닛
			MultiSelectable = 0x2,	// action_functions::unit_can_be_multi_selected
			SelectableByViewer = 0x4,	// 자체 규칙(IsSelectableByViewer): 숨김·안개·미탐지·선택 불가 타입 제외. 내 유닛은 안개·탐지 무관
		};
	}

	// unit_t::status_flags 원본 비트 (1.16.1 배치). 아래에 없는 비트는 계약에 포함되지 않음
	// 0x8, 0x4000, 0x400000은 OpenBW에서도 의미 미상 — 사용 금지
	namespace UnitStatusFlags
	{
		enum : uint32_t
		{
			None = 0,
			Completed = 0x1,
			GroundedBuilding = 0x2,
			Flying = 0x4,
			Burrowed = 0x10,
			InBunker = 0x20,
			Loaded = 0x40,
			RequiresDetector = 0x100,
			Cloaked = 0x200,
			Disabled = 0x400,
			PassivelyCloaked = 0x800,
			OrderNotInterruptible = 0x1000,
			IscriptNoBrk = 0x2000,
			CannotAttack = 0x8000,
			CanTurn = 0x10000,
			CanMove = 0x20000,
			Collision = 0x40000,
			Immovable = 0x80000,
			GroundUnit = 0x100000,
			NoCollide = 0x200000,
			Gathering = 0x800000,
			TurretWalking = 0x1000000,
			Invincible = 0x4000000,
			ReadyToAttack = 0x8000000,
			SpeedUpgrade = 0x10000000,
			CooldownUpgrade = 0x20000000,
			Hallucination = 0x40000000,
			LifetimeExpired = 0x80000000,
		};
	}



	// tile_t::flags 원본 비트 (1.16.1 배치). 아래에 없는 비트는 계약에 포함되지 않음
	namespace MegatileFlags
	{
		enum : uint16_t
		{
			None = 0,
			HasCreep = 0x40,
		};
	}

	// tile_t와 1:1 (OpenBW 표현 그대로)
	// visible / explored는 플레이어별 비트이며 반전 저장: 비트 i가 1 = 플레이어 i가 볼 수 없음 / 탐사하지 않음
	struct MegatileState
	{
		uint8_t  visible;
		uint8_t  explored;
		uint16_t flags;		// MegatileFlags
	};
	static_assert(std::is_trivially_copyable_v<MegatileState>&& std::is_standard_layout_v<MegatileState>);

	// unit_type_t::flags 원본 비트 (1.16.1 units.dat 배치). 아래에 없는 비트는 계약에 포함되지 않음
	namespace UnitTypeFlags
	{
		enum : uint32_t
		{
			None = 0,
			Building = 0x1,
			Turret = 0x10,		// 본체에 붙는 서브유닛 (시즈 탱크 포탑 등)
		};
	}

	struct UnitTypeData
	{
		int32_t  placement_width;	// unit_type_t::placement_size (SC 픽셀)
		int32_t  placement_height;
		uint32_t flags;				// UnitTypeFlags (unit_type_t::flags 비트 그대로)
	};
	static_assert(std::is_trivially_copyable_v<UnitTypeData>&& std::is_standard_layout_v<UnitTypeData>);
}
