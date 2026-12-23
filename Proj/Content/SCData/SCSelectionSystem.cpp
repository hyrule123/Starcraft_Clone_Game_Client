#include "Content/pch.h"
#include "SCSelectionSystem.h"

#include <Engine/Manager/RenderManager.h>

#include <Content/Scene/MainGameScene.h>

#include <SCSimulator/Include/SCSimulatorAPI.h>

namespace sc
{
	SCSelectionSystem::SCSelectionSystem(MainGameScene* owner_scene)
		: owner_scene_(owner_scene)
	{}
	void SCSelectionSystem::Update(const PlayerInputFrame& player_input)
	{
		// 원작: 폭 또는 높이가 이 값 이하면 드래그가 아니라 클릭 (OpenBW end_drag_select)
		constexpr int32_t kClickThreshold = 4;

		// down을 먼저 처리해야 같은 프레임에 down/up이 함께 와도 클릭으로 처리됨
		if (player_input.left_down)
		{
			is_dragging_ = true;
			drag_from_ = player_input.mouse_sc;
		}

		if (!is_dragging_)
		{
			return;
		}

		DrawDragBox(player_input.mouse_sc);

		if (player_input.left_up)
		{
			is_dragging_ = false;

			int2 from = drag_from_;
			int2 to = player_input.mouse_sc;
			if (from.x > to.x) { std::swap(from.x, to.x); }
			if (from.y > to.y) { std::swap(from.y, to.y); }

			// 드래그 영역이 작으면 클릭으로 처리
			if (to.x - from.x <= kClickThreshold || to.y - from.y <= kClickThreshold)
			{
				// 정규화한 from(좌상단)으로 판정 — OpenBW와 동일
				uint32_t unit_id = SCSim::kInvalidUnitId;
				const bool picked = SCSim_PickUnitAt(owner_scene_->GetSCSimContext(), owner_scene_->GetLocalPlayer(),
					from.x, from.y, &unit_id);
				CHECK_F(picked, "SCSim_PickUnitAt failed: {}", SCSim_GetLastError());

				SelectByClick(unit_id);
			}
			else
			{
				SelectByRect(from, to);
			}
		}
	}
	void SCSelectionSystem::SelectByClick(uint32_t unit_id)
	{
		if (unit_id == SCSim::kInvalidUnitId) { return; }
		const bool queued = SCSim_PushAction(owner_scene_->GetSCSimContext(), owner_scene_->GetLocalPlayer(), SCSim::MakeSelect(&unit_id, 1));
		CHECK_F(queued, "SCSim_PushAction(Select) failed: {}", SCSim_GetLastError());
	}

	void SCSelectionSystem::SelectByRect(int2 sc_min, int2 sc_max)
	{
		SCSim::Context* sc_ctx = owner_scene_->GetSCSimContext();
		const SCSim::Player local_player = owner_scene_->GetLocalPlayer();
		const int32_t local_id = static_cast<int32_t>(local_player);
		constexpr int32_t kNeutralId = static_cast<int32_t>(SCSim::Player::Neutral);

		const uint32_t* found_units = nullptr;
		const int32_t count = SCSim_FindUnitsInRect(sc_ctx, sc_min.x, sc_min.y, sc_max.x, sc_max.y, &found_units);
		CHECK_F(0 <= count, "SCSim_FindUnitsInRect failed: {}", SCSim_GetLastError());

		// 빈 영역 드래그: 기존의 선택 상태를 건드리지 않음
		if (count == 0) { return; }

		// 출력 버퍼는 호출자 소유 (count칸)
		std::vector<uint32_t> select_flags(static_cast<size_t>(count), 0);
		const bool result = SCSim_GetSelectInfo(sc_ctx, local_player, found_units, count, select_flags.data());
		CHECK_F(result, "SCSim_GetSelectInfo failed: {}", SCSim_GetLastError());

		// 소유자별 분류 (finder 순서 유지)
		std::vector<uint32_t> selection;					// 내 유닛 중 다중 선택 가능한 것, 최대 12개
		uint32_t first_own = SCSim::kInvalidUnitId;
		uint32_t first_other = SCSim::kInvalidUnitId;		// 내 것이 아닌 비중립(적·동맹)
		uint32_t first_neutral = SCSim::kInvalidUnitId;

		for (size_t i = 0; i < select_flags.size(); ++i)
		{
			// 뷰어가 선택 불가능할 경우 무시
			if ((select_flags[i] & SCSim::SelectInfoFlags::SelectableByViewer) == 0) { continue; }

			const uint32_t unit_id = found_units[i];
			const SCSim::UnitData* unit_data = owner_scene_->GetUnitData(unit_id);
			if (unit_data == nullptr) { continue; }

			if (unit_data->owner == local_id)
			{
				if (first_own == SCSim::kInvalidUnitId) { first_own = unit_id; }

				const bool is_multi = (select_flags[i] & SCSim::SelectInfoFlags::MultiSelectable) != 0;
				if (is_multi && selection.size() < static_cast<size_t>(SCSim::kMaxSelection))
				{
					selection.push_back(unit_id);
				}
			}
			else if (unit_data->owner == kNeutralId)
			{
				if (first_neutral == SCSim::kInvalidUnitId) { first_neutral = unit_id; }
			}
			else
			{
				if (first_other == SCSim::kInvalidUnitId) { first_other = unit_id; }
			}
		}

		// 다중 선택할 내 유닛이 없으면 하나만: 내 것(건물 등) → 적·동맹 → 중립
		if (selection.empty())
		{
			uint32_t single = first_own;
			if (single == SCSim::kInvalidUnitId) { single = first_other; }
			if (single == SCSim::kInvalidUnitId) { single = first_neutral; }

			// 선택할 수 있는 유닛이 없음: 기존의 선택 상태를 건드리지 않음
			if (single == SCSim::kInvalidUnitId) { return; }

			selection.push_back(single);
		}

		const bool queued = SCSim_PushAction(sc_ctx, local_player, SCSim::MakeSelect(selection.data(), static_cast<int32_t>(selection.size())));
		CHECK_F(queued, "SCSim_PushAction(Select) failed: {}", SCSim_GetLastError());
	}

	void SCSelectionSystem::DrawDragBox(int2 drag_to) const
	{
		DebugDrawPerInstanceData dbg_rect = {};

		const float2 pos = ScToWorld(static_cast<float>(drag_from_.x + drag_to.x) * 0.5f, static_cast<float>(drag_from_.y + drag_to.y) * 0.5f);

		const float3 scale = { static_cast<float>(std::abs(drag_from_.x - drag_to.x)), static_cast<float>(std::abs(drag_from_.y - drag_to.y)), 1.0f };

		dbg_rect.world_mat = matrix::CreateScale(scale) * matrix::CreateTranslation(pos.x, pos.y, 0.0f);
		dbg_rect.color = float3{ 0.0f, 1.0f, 0.0f };

		engine::RenderManager::GetInst().PushDebugRect(dbg_rect);
	}
}