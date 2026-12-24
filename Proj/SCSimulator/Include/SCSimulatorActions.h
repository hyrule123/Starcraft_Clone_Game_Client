#pragma once
#include <SCSimulator/Include/SCSimulatorEnums.h>
#include <SCSimulator/Include/SCSimulatorTypes.h>

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <type_traits>

// 원작(1.16.1) 액션 형식. 리플레이에 기록되는 바이트와 동일 (앞에 붙는 player_id 1바이트는 제외)
// Content는 Make~ 함수로 ActionBytes를 만들어 SCSim_PushAction에 넘김

namespace SCSim
{
	// 원작 액션 번호 (OpenBW read_action의 case 값). SCSim_PushAction이 받는 것만 정의
	enum class ActionId : uint8_t
	{
		Select = 9,
		Build = 12,
		SetAlliances = 14,
		RightClick = 20,
		TargetedOrder = 21,
		Liftoff = 47,
	};

	// 액션 하나의 바이트. 앞 size바이트만 유효. size 0 = 무효(Make~ 실패) → SCSim_PushAction이 거부
	struct ActionBytes
	{
		uint8_t  data[32];
		uint32_t size;
	};
	static_assert(std::is_trivially_copyable_v<ActionBytes>&& std::is_standard_layout_v<ActionBytes>);

	// ---- 액션별 허용 오더 ----
	// OrderType에는 시뮬레이션 내부 상태(Nothing, Guard 등)가 섞여 있어, 액션마다 허용하는 값만 따로 모음
	// 추가할 때는 enum과 바로 아래 IsAllowed의 case를 함께 고칠 것 (Make~와 DLL 검사가 모두 IsAllowed를 사용)

	// 건설 (MakeBuild). CTFCOP2(실행 시 예외), CreateProtossBuilding(실행 코드 없음)은 OpenBW 미구현이라 제외
	enum class BuildOrderType : int32_t
	{
		DroneStartBuild = static_cast<int32_t>(OrderType::DroneStartBuild),	// 드론
		PlaceBuilding = static_cast<int32_t>(OrderType::PlaceBuilding),	// SCV
		PlaceProtossBuilding = static_cast<int32_t>(OrderType::PlaceProtossBuilding),	// 프로브
		PlaceAddon = static_cast<int32_t>(OrderType::PlaceAddon),	// 애드온을 짓는 테란 건물
		BuildNydusExit = static_cast<int32_t>(OrderType::BuildNydusExit),	// unit_type = 선택한 건물 자신의 타입
		BuildingLand = static_cast<int32_t>(OrderType::BuildingLand),	// unit_type = 선택한 건물 자신의 타입
	};

	constexpr bool IsAllowed(BuildOrderType order_type)
	{
		switch (order_type)
		{
		case BuildOrderType::DroneStartBuild:
		case BuildOrderType::PlaceBuilding:
		case BuildOrderType::PlaceProtossBuilding:
		case BuildOrderType::PlaceAddon:
		case BuildOrderType::BuildNydusExit:
		case BuildOrderType::BuildingLand:
			return true;
		}
		return false;
	}

	// 대상이나 위치를 클릭하는 명령 (MakeTargetedOrder)
	// TODO: 원작 UI가 실제로 보내는 오더 번호인지 리플레이로 대조. 핵 공격은 번호 확인 후 추가
	// Stop, HoldPosition 등은 전용 액션이 따로 있으므로 여기에 넣지 않음
	enum class TargetedOrderType : int32_t
	{
		// 기본
		Move = static_cast<int32_t>(OrderType::Move),
		AttackDefault = static_cast<int32_t>(OrderType::AttackDefault),	// 유닛을 찍은 공격 (대상 있음)
		AttackMove = static_cast<int32_t>(OrderType::AttackMove),		// 땅을 찍은 공격 (대상 없음)
		Patrol = static_cast<int32_t>(OrderType::Patrol),

		// 일꾼, 건물, 수송
		Repair = static_cast<int32_t>(OrderType::Repair),
		Harvest1 = static_cast<int32_t>(OrderType::Harvest1),
		RallyPointUnit = static_cast<int32_t>(OrderType::RallyPointUnit),
		RallyPointTile = static_cast<int32_t>(OrderType::RallyPointTile),
		MoveUnload = static_cast<int32_t>(OrderType::MoveUnload),

		// 테란
		FireYamatoGun = static_cast<int32_t>(OrderType::FireYamatoGun),
		CastLockdown = static_cast<int32_t>(OrderType::CastLockdown),
		CastEMPShockwave = static_cast<int32_t>(OrderType::CastEMPShockwave),
		CastIrradiate = static_cast<int32_t>(OrderType::CastIrradiate),
		CastDefensiveMatrix = static_cast<int32_t>(OrderType::CastDefensiveMatrix),
		CastScannerSweep = static_cast<int32_t>(OrderType::CastScannerSweep),
		CastRestoration = static_cast<int32_t>(OrderType::CastRestoration),
		CastOpticalFlare = static_cast<int32_t>(OrderType::CastOpticalFlare),
		PlaceMine = static_cast<int32_t>(OrderType::PlaceMine),

		// 저그
		CastDarkSwarm = static_cast<int32_t>(OrderType::CastDarkSwarm),
		CastPlague = static_cast<int32_t>(OrderType::CastPlague),
		CastConsume = static_cast<int32_t>(OrderType::CastConsume),
		CastParasite = static_cast<int32_t>(OrderType::CastParasite),
		CastSpawnBroodlings = static_cast<int32_t>(OrderType::CastSpawnBroodlings),
		CastEnsnare = static_cast<int32_t>(OrderType::CastEnsnare),
		CastInfestation = static_cast<int32_t>(OrderType::CastInfestation),

		// 프로토스
		CastPsionicStorm = static_cast<int32_t>(OrderType::CastPsionicStorm),
		CastHallucination = static_cast<int32_t>(OrderType::CastHallucination),
		CastRecall = static_cast<int32_t>(OrderType::CastRecall),
		CastStasisField = static_cast<int32_t>(OrderType::CastStasisField),
		CastDisruptionWeb = static_cast<int32_t>(OrderType::CastDisruptionWeb),
		CastMindControl = static_cast<int32_t>(OrderType::CastMindControl),
		CastFeedback = static_cast<int32_t>(OrderType::CastFeedback),
		CastMaelstrom = static_cast<int32_t>(OrderType::CastMaelstrom),
	};

	constexpr bool IsAllowed(TargetedOrderType order_type)
	{
		switch (order_type)
		{
		case TargetedOrderType::Move:
		case TargetedOrderType::AttackDefault:
		case TargetedOrderType::AttackMove:
		case TargetedOrderType::Patrol:
		case TargetedOrderType::Repair:
		case TargetedOrderType::Harvest1:
		case TargetedOrderType::RallyPointUnit:
		case TargetedOrderType::RallyPointTile:
		case TargetedOrderType::MoveUnload:
		case TargetedOrderType::FireYamatoGun:
		case TargetedOrderType::CastLockdown:
		case TargetedOrderType::CastEMPShockwave:
		case TargetedOrderType::CastIrradiate:
		case TargetedOrderType::CastDefensiveMatrix:
		case TargetedOrderType::CastScannerSweep:
		case TargetedOrderType::CastRestoration:
		case TargetedOrderType::CastOpticalFlare:
		case TargetedOrderType::PlaceMine:
		case TargetedOrderType::CastDarkSwarm:
		case TargetedOrderType::CastPlague:
		case TargetedOrderType::CastConsume:
		case TargetedOrderType::CastParasite:
		case TargetedOrderType::CastSpawnBroodlings:
		case TargetedOrderType::CastEnsnare:
		case TargetedOrderType::CastInfestation:
		case TargetedOrderType::CastPsionicStorm:
		case TargetedOrderType::CastHallucination:
		case TargetedOrderType::CastRecall:
		case TargetedOrderType::CastStasisField:
		case TargetedOrderType::CastDisruptionWeb:
		case TargetedOrderType::CastMindControl:
		case TargetedOrderType::CastFeedback:
		case TargetedOrderType::CastMaelstrom:
			return true;
		}
		return false;
	}

	// 액션별 바이트 배치 (리틀 엔디언). Make~와 DLL 검사 코드 전용 — Content에서 직접 채우지 말 것
	namespace wire
	{
#pragma pack(push, 1)
		struct Select	// 가변 길이: 실제 크기는 SelectSize(count)
		{
			uint8_t  action_id;
			uint8_t  count;
			uint16_t unit_ids[static_cast<size_t>(kMaxSelection)];
		};

		struct Build
		{
			uint8_t  action_id;
			uint8_t  order_type;
			uint16_t tile_x;
			uint16_t tile_y;
			uint16_t unit_type;
		};

		struct SetAlliances
		{
			uint8_t  action_id;
			uint32_t alliances;		// 플레이어당 2비트, 플레이어 0이 최하위
		};

		struct RightClick
		{
			uint8_t  action_id;
			int16_t  x;
			int16_t  y;
			uint16_t target_unit_id;
			uint16_t target_unit_type;
			uint8_t  queue;
		};

		struct TargetedOrder
		{
			uint8_t  action_id;
			int16_t  x;
			int16_t  y;
			uint16_t target_unit_id;
			uint16_t target_unit_type;
			uint8_t  order_type;
			uint8_t  queue;
		};

		struct Liftoff
		{
			uint8_t  action_id;
			int16_t  x;
			int16_t  y;
		};
#pragma pack(pop)

		// 외부(원작)에서 정해진 형식이라 크기를 고정
		static_assert(sizeof(Select) == 26);
		static_assert(sizeof(Build) == 8);
		static_assert(sizeof(SetAlliances) == 5);
		static_assert(sizeof(RightClick) == 10);
		static_assert(sizeof(TargetedOrder) == 11);
		static_assert(sizeof(Liftoff) == 5);

		constexpr size_t SelectSize(size_t count)
		{
			return offsetof(Select, unit_ids) + count * sizeof(uint16_t);
		}

		// value가 필드 타입에 손실 없이 들어가는지
		template<typename Field, typename Value>
		constexpr bool Fits(Value value)
		{
			return static_cast<Value>(static_cast<Field>(value)) == value;
		}

		// unit_id_32 → 원작 16비트 ID (슬롯 11비트 + 세대 하위 5비트). 의도적으로 자름
		constexpr uint16_t ToUnitId16(uint32_t unit_id)
		{
			return static_cast<uint16_t>(unit_id & 0xFFFFu);
		}

		template<typename T>
		inline ActionBytes ToActionBytes(const T& src, size_t size = sizeof(T))
		{
			static_assert(std::is_trivially_copyable_v<T>);
			static_assert(sizeof(T) <= sizeof(ActionBytes::data));

			ActionBytes action = {};
			std::memcpy(action.data, &src, size);
			action.size = static_cast<uint32_t>(size);
			return action;
		}
	}	// namespace wire

	// ---- Make~ ----
	// 값이 필드 폭에 들어가지 않으면 size 0(무효)을 반환. 허용되지 않은 오더도 무효
	// 맵 범위, 유닛 타입 범위 등은 SCSim_PushAction이 검사
	// 유닛 ID는 32비트 ID를 그대로 넘기면 됨 (내부에서 16비트로 자름)
	//  - 세대가 5비트로 줄어, 같은 슬롯이 32의 배수만큼 재사용된 오래된 ID는 새 유닛으로 오인될 수 있음
	//  - 최근 스냅샷에서 얻은 ID를 쓸 것

	// 선택 교체. count 0~kMaxSelection, 0이면 선택 해제 (unit_ids nullptr 허용)
	// 적용 시점에 사망·숨김인 유닛은 제외됨
	// 다중 선택 가능 여부는 두 번째 원소부터만 검사됨(OpenBW) → 정제는 Content 책임
	inline ActionBytes MakeSelect(const uint32_t* unit_ids, int32_t count)
	{
		if (count < 0 || count > kMaxSelection || (count > 0 && !unit_ids))
		{
			return {};
		}

		wire::Select select = {};
		select.action_id = static_cast<uint8_t>(ActionId::Select);
		select.count = static_cast<uint8_t>(count);
		for (int32_t i = 0; i < count; ++i)
		{
			select.unit_ids[i] = wire::ToUnitId16(unit_ids[i]);
		}
		return wire::ToActionBytes(select, wire::SelectSize(static_cast<size_t>(count)));
	}

	// 선택된 유닛들에게 원작 우클릭. 유닛마다 대상에 맞는 명령(이동·공격·채취·탑승·수리·랠리 등)을 시뮬레이션이 고름
	// 대상 유닛 없음: kInvalidUnitId, 대상 타입 없음: UnitType::None
	// 대상 유닛은 그대로 믿음 — 안개·미탐지 유닛을 대상으로 넘기지 않는 것은 Content 책임
	// queue: 유닛별 오더 예약(Shift). 명령 큐와는 별개
	inline ActionBytes MakeRightClick(int32_t x, int32_t y, uint32_t target_unit_id, UnitType target_unit_type, bool queue)
	{
		const int32_t type_value = static_cast<int32_t>(target_unit_type);
		if (!wire::Fits<int16_t>(x) || !wire::Fits<int16_t>(y) || !wire::Fits<uint16_t>(type_value))
		{
			return {};
		}

		wire::RightClick right_click = {};
		right_click.action_id = static_cast<uint8_t>(ActionId::RightClick);
		right_click.x = static_cast<int16_t>(x);
		right_click.y = static_cast<int16_t>(y);
		right_click.target_unit_id = wire::ToUnitId16(target_unit_id);
		right_click.target_unit_type = static_cast<uint16_t>(type_value);
		right_click.queue = queue ? 1 : 0;
		return wire::ToActionBytes(right_click);
	}

	// 선택된 유닛들에게 대상이나 위치를 지정하는 명령. 대상과 queue의 의미는 MakeRightClick과 같음
	inline ActionBytes MakeTargetedOrder(TargetedOrderType order_type, int32_t x, int32_t y,
		uint32_t target_unit_id, UnitType target_unit_type, bool queue)
	{
		const int32_t order_value = static_cast<int32_t>(order_type);
		const int32_t type_value = static_cast<int32_t>(target_unit_type);
		if (!IsAllowed(order_type) || !wire::Fits<int16_t>(x) || !wire::Fits<int16_t>(y) ||
			!wire::Fits<uint16_t>(type_value))
		{
			return {};
		}

		wire::TargetedOrder order = {};
		order.action_id = static_cast<uint8_t>(ActionId::TargetedOrder);
		order.x = static_cast<int16_t>(x);
		order.y = static_cast<int16_t>(y);
		order.target_unit_id = wire::ToUnitId16(target_unit_id);
		order.target_unit_type = static_cast<uint16_t>(type_value);
		order.order_type = static_cast<uint8_t>(order_value);
		order.queue = queue ? 1 : 0;
		return wire::ToActionBytes(order);
	}

	// 단일 선택된 유닛에게 건설 명령
	// order_type은 선택한 유닛에 맞는 값을 고름 (BuildOrderType 주석 참고)
	// 애드온은 애드온 자신의 좌상단 타일 좌표를 넘김 (본체 위치는 시뮬레이션이 역산)
	// 선택이 단일 유닛이 아니거나, 그 건설을 할 수 없거나, 배치 불가·자원 부족이면 적용 시점에 무시됨
	inline ActionBytes MakeBuild(BuildOrderType order_type, UnitType unit_type, uint32_t tile_x, uint32_t tile_y)
	{
		const int32_t order_value = static_cast<int32_t>(order_type);
		const int32_t type_value = static_cast<int32_t>(unit_type);
		if (!IsAllowed(order_type) || !wire::Fits<uint16_t>(type_value) ||
			!wire::Fits<uint16_t>(tile_x) || !wire::Fits<uint16_t>(tile_y))
		{
			return {};
		}

		wire::Build build = {};
		build.action_id = static_cast<uint8_t>(ActionId::Build);
		build.order_type = static_cast<uint8_t>(order_value);
		build.tile_x = static_cast<uint16_t>(tile_x);
		build.tile_y = static_cast<uint16_t>(tile_y);
		build.unit_type = static_cast<uint16_t>(type_value);
		return wire::ToActionBytes(build);
	}

	// 단일 선택된 건물을 이륙. x, y는 건물 자신의 위치 (UnitData::x, y)
	// 선택이 단일 유닛이 아니거나, 이륙할 수 없는 상태(건설·연구·업그레이드 중, 이륙 불가 유닛 등)면 적용 시점에 무시됨
	inline ActionBytes MakeLiftoff(int32_t x, int32_t y)
	{
		if (!wire::Fits<int16_t>(x) || !wire::Fits<int16_t>(y))
		{
			return {};
		}

		wire::Liftoff liftoff = {};
		liftoff.action_id = static_cast<uint8_t>(ActionId::Liftoff);
		liftoff.x = static_cast<int16_t>(x);
		liftoff.y = static_cast<int16_t>(y);
		return wire::ToActionBytes(liftoff);
	}

	// 동맹 설정 행 전체를 교체 (원작 동맹 메뉴)
	// alliances: Player::kCount(12)개, 값은 AllianceState. 자기 자신·중립(11) 항목은 현재 값 그대로 넘겨야 함
	inline ActionBytes MakeSetAlliances(const int32_t* alliances, int32_t count)
	{
		if (!alliances || count != static_cast<int32_t>(Player::kCount))
		{
			return {};
		}

		uint32_t packed = 0;
		for (int32_t i = 0; i < count; ++i)
		{
			const int32_t value = alliances[i];
			if (value < 0 || value > 3)	// 2비트
			{
				return {};
			}
			packed |= static_cast<uint32_t>(value) << (i * 2);
		}

		wire::SetAlliances set_alliances = {};
		set_alliances.action_id = static_cast<uint8_t>(ActionId::SetAlliances);
		set_alliances.alliances = packed;
		return wire::ToActionBytes(set_alliances);
	}
}	// namespace SCSim