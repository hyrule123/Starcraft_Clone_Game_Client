// SCSimulatorAPI.h
#pragma once
#include <SCSimulator/Include/SCSimulatorActions.h>
#include <SCSimulator/Include/SCSimulatorEnums.h>
#include <SCSimulator/Include/SCSimulatorTypes.h>

#include <cstdint>

#ifdef SCSIMULATOR_EXPORTS
#define SCSIM_API __declspec(dllexport)
#else
#define SCSIM_API __declspec(dllimport)
#endif

extern "C" {
	// 같은 스레드에서 다음 SCSim_ 호출 전까지 유효. 실패한 호출만 덮어씀
	SCSIM_API const char* SCSim_GetLastError();

#pragma region CREATION/DESTROY
	// 실패 시 nullptr. 원인은 SCSim_GetLastError()로 확인
	SCSIM_API SCSim::Context* SCSim_Create(const char* mpq_dir);
	SCSIM_API void          SCSim_Destroy(SCSim::Context* ctx);
#pragma endregion CREATION/DESTROY

#pragma region ONCE PER LIFETIME
	SCSIM_API bool SCSim_LoadMap(SCSim::Context* ctx, const char* map_path, bool create_map_units);

	// 1.16.1 이하 형식의 리플레이(.rep)를 로드. 맵은 리플레이 안에 들어 있어 따로 로드하지 않음
	// LoadMap과 LoadReplay는 합쳐서 컨텍스트당 한 번만 호출 가능. 실패하면 컨텍스트를 버리고 새로 만들 것
	// 이후 SCSim_NextFrame이 기록된 명령을 재생하며, SCSim_PushAction과 상태를 바꾸는 디버그 API는 거부됨
	// 컴퓨터 플레이어의 AI는 재현되지 않음 (OpenBW 미구현)
	SCSIM_API bool SCSim_LoadReplay(SCSim::Context* ctx, const char* replay_path);

	// 리플레이로 로드한 컨텍스트에서만 성공
	SCSIM_API bool SCSim_GetReplayInfo(const SCSim::Context* ctx, SCSim::ReplayInfo* out);

	// 리플레이 안의 맵 데이터(scenario.chk 내용). 리플레이로 로드한 컨텍스트에서만 성공
	// 포인터와 내용은 컨텍스트 수명 동안 유효. 실패 시 false, *out_data = nullptr, *out_size = 0
	SCSIM_API bool SCSim_GetReplayMapData(const SCSim::Context* ctx, const uint8_t** out_data, uint32_t* out_size);

	// Sprite 타입 별로 sprites.dat 전체(sprite_type id = 인덱스)를 컨텍스트 소유 버퍼로, 포인터는 컨텍스트 수명 동안 유효
	// 데이터 버퍼의 크기는 크지 않으나, 1회 로드 시 불변 -> 초기화 시 1회만 호출
	// 성공 시 개수를 반환, 실패 시 -1
	SCSIM_API int32_t SCSim_GetSpriteTypes(SCSim::Context* ctx, const SCSim::SpriteTypeData** out);

	// 유닛 타입별 고정 데이터(UnitType = 인덱스)를 컨텍스트 소유 버퍼로, 포인터는 컨텍스트 수명 동안 유효
	// 맵·리플레이 로드 후 불변 -> 로드 직후 1회만 호출
	// 성공 시 개수(kMaxUnitTypes)를 반환, 실패 시 -1이며 *out = nullptr
	SCSIM_API int32_t SCSim_GetUnitTypes(SCSim::Context* ctx, const SCSim::UnitTypeData** out);
#pragma endregion ONCE PER LIFETIME

	// 쌓인 명령을 적용(플레이어 0→7, 플레이어 안에서는 접수 순서)한 뒤 1틱 진행
	// 리플레이: 기록된 명령을 파일 순서대로 적용한 뒤 1틱 진행. 끝 프레임에서 호출하면 실패(컨텍스트는 계속 조회 가능)
	SCSIM_API bool SCSim_NextFrame(SCSim::Context* ctx);
	SCSIM_API int32_t SCSim_GetCurrentFrame(const SCSim::Context* ctx);


	// ---- 명령 API ----
	// 액션 하나를 owner(0~7)의 큐에 넣음. 액션은 SCSim::Make~ 함수로 만듦 (SCSimulatorActions.h)
	// 즉시 적용하지 않고, 다음 SCSim_NextFrame이 틱을 진행하기 직전에 접수 순서대로 적용
	// 반환 true = 큐에 접수됨 (실제로 적용됐다는 뜻이 아님)
	// 반환 false = 접수되지 않음: 무효 액션(size 0), 허용되지 않은 액션, 형식·값·맵 범위 오류, 리플레이 재생 중
	// 적용 시점에 시뮬레이션이 거부한 명령은 알림 없이 버려짐
	// 명령 대상은 적용 시점에 선택된 유닛 — 앞서 접수한 Select가 먼저 적용됨
	// 적용 시점에 대상 유닛이 사라졌으면 대상 없는 명령으로 진행 (OpenBW와 동일)
	SCSIM_API bool SCSim_PushAction(SCSim::Context* ctx, SCSim::Player owner, const SCSim::ActionBytes& action);

	// owner(0~7)의 현재 선택(사망 유닛 제외)을 owner별 컨텍스트 소유 버퍼에 채움
	// 포인터는 컨텍스트 수명 동안 유효, 내용은 같은 owner의 다음 GetSelection 호출 전까지 유효
	// 자동 갱신되지 않음 — NextFrame 이후 다시 조회할 것. 접수만 된 Select는 아직 반영되지 않음
	// 반환: 개수(0~kMaxSelection), 실패 시 -1이며 *out_unit_ids = nullptr
	SCSIM_API int32_t SCSim_GetSelection(SCSim::Context* ctx, SCSim::Player owner, const uint32_t** out_unit_ids);

	// viewer(0~7) 기준으로 unit_ids[i]의 선택 판정 정보를 out_flags[i]에 기록 (SelectInfoFlags)
	// 입력 순서 그대로, 필터링 없음 — 무효 ID는 None
	// unit_ids와 out_flags는 모두 count칸. count 0~kMaxUnits (0이면 두 포인터 모두 nullptr 허용). 실패 시 false
	SCSIM_API bool SCSim_GetSelectInfo(SCSim::Context* ctx, SCSim::Player viewer, const uint32_t* unit_ids, int32_t count, uint32_t* out_flags);

	// visible, hidden 상태의 모든 유닛을 컨텍스트 소유 버퍼에 채움
	// 포인터는 컨텍스트 수명 동안 유효, 내용은 다음 NextFrame / GetUnits 호출 전까지 유효
	// 반환: 개수, 실패 시 -1이며 *out_units = nullptr
	SCSIM_API int32_t SCSim_GetUnits(SCSim::Context* ctx, const SCSim::UnitData** out_units);

	// [left, right) × [top, bottom) 영역과 겹치는 유닛 ID를 컨텍스트 소유 버퍼에 채움 (SC 픽셀 좌표)
	// 판정은 OpenBW find_units와 동일 — unit finder 박스(units.dat dimensions) 겹침
	// unit finder 기본 동작으로 숨김·터렛·사망 유닛만 제외. 시야·탐지·선택 가능 여부는 SCSim_GetSelectInfo로 조회
	// 순서는 finder 순서(x 경계 정렬) 그대로. 맵 밖 영역은 거부하지 않음(결과가 비거나 일부만 나옴)
	// 포인터는 컨텍스트 수명 동안 유효, 내용은 다음 FindUnitsInRect 호출 전까지 유효
	// 반환: 개수(0~kMaxUnits), 실패(left > right 또는 top > bottom 포함) 시 -1이며 *out_unit_ids = nullptr
	SCSIM_API int32_t SCSim_FindUnitsInRect(SCSim::Context* ctx, int32_t left, int32_t top,
		int32_t right, int32_t bottom, const uint32_t** out_unit_ids);

	// viewer(0~7)가 (x, y)를 클릭했을 때 선택되는 유닛 하나 (SC 픽셀 좌표)
	// 숨김·안개·미탐지·선택 불가 타입은 제외 (자기 유닛은 안개·탐지 무관)
	// 겹치면 앞쪽 유닛의 불투명 픽셀 우선, 앞쪽이 투명하면 placement_size가 작은 쪽
	// 상태를 바꾸지 않는 조회. 대상이 없거나 맵 밖이면 true, *out_unit_id = kInvalidUnitId
	// 실패 시 false, *out_unit_id = kInvalidUnitId (out_unit_id가 nullptr이 아닐 때)
	SCSIM_API bool SCSim_PickUnitAt(SCSim::Context* ctx, SCSim::Player viewer, int32_t x, int32_t y, uint32_t* out_unit_id);

	// 무효·사망 ID면 실패, hidden 유닛도 조회 가능(GetUnit과 동일)
	SCSIM_API bool SCSim_GetUnitVitals(SCSim::Context* ctx, uint32_t unit_id, SCSim::UnitVitals* out);

	// 살아 있는 스프라이트·이미지 전체(숨김 포함)를 컨텍스트 소유 버퍼에 채움
	// 스프라이트 순서는 정해져 있지 않음. 이미지는 스프라이트별로 OpenBW 목록 순서(앞 = 맨 위층)
	// 포인터는 컨텍스트 수명 동안 유효, 내용은 다음 NextFrame / GetSprites 호출 전까지 유효
	// 버퍼 오버플로(정상 상태에서는 발생하지 않음) 시 실패
	SCSIM_API bool SCSim_GetSprites(SCSim::Context* ctx, SCSim::SpriteSnapshot* out);

	// 플레이어 12명분(Player 순서)을 컨텍스트 소유 버퍼에 채움
	// 포인터는 컨텍스트 수명 동안 유효, 내용은 다음 GetPlayers 호출 전까지 유효
	// 반환: 개수, 실패 시 -1이며 *out_players = nullptr
	SCSIM_API int32_t SCSim_GetPlayers(SCSim::Context* ctx, const SCSim::PlayerData** out_players);

	// 맵 전체 타일(Megatile) 상태를 컨텍스트 소유 버퍼에 채움 (행 우선, index = y * width + x)
	// 포인터는 컨텍스트 수명 동안 유효, 내용은 다음 NextFrame / GetTiles 호출 전까지 유효
	// 성공 시 *out_width_megatile, *out_height_megatile = 메가타일 기준 맵 크기(1~kMaxMapMegatiles)
	// 실패 시 false, *out_megatile_states = nullptr, *out_width_megatile = *out_height_megatile = 0
	SCSIM_API bool SCSim_GetMegatileStates(SCSim::Context* ctx, const SCSim::MegatileState** out_megatile_states,
		uint32_t* out_width_megatile, uint32_t* out_height_megatile);

	// ---- 디버그 API ----
	// "입력은 명령 API로만" 원칙의 예외. 원작 트리거 액션으로 가능한 상태 변경만 허용

	// 플레이어 자원을 지정 값으로 설정 (owner 0~7). 맵 트리거 Set Resources(Set To)와 동일하게
	// 현재 보유량과 누적 채취량(점수용)을 같은 값으로 덮어씀. 음수는 실패
	SCSIM_API bool SCSim_Debug_SetResources(SCSim::Context* ctx, SCSim::Player owner, int32_t minerals, int32_t gas);

	// 명령 큐를 거치지 않고 즉시 적용됨 — 네트워크 플레이에서는 사용 불가

	// 실패 시 kInvalidUnitId. 맵 밖 좌표는 거부되지 않고 경계 안으로 보정됨
	SCSIM_API uint32_t SCSim_Debug_CreateUnit(SCSim::Context* ctx, SCSim::UnitType unit_type,
		SCSim::Player owner, int32_t x, int32_t y);

	// 접수되어 다음 NextFrame에서 적용될 명령 개수 (owner 0~7). 실패 시 kInvalidSize
	SCSIM_API uint32_t SCSim_Debug_GetCommandQueueCount(SCSim::Context* ctx, SCSim::Player owner);
}