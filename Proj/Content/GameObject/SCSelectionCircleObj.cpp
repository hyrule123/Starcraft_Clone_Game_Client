#include "Content/pch.h"
#include "SCSelectionCircleObj.h"

#include <Content/Component/SCImageRenderer.h>

#include <Content/SCData/SCResourceManager.h>

#include <Content/SCData/Image/SCSpriteCommon.h>

#include <Engine/Game/Component/Transform.h>

namespace sc
{
	SCSelectionCircleObj::SCSelectionCircleObj()
		: Super(SCSelectionCircleObj::kClassConcreteName)
	{}
	SCSelectionCircleObj::~SCSelectionCircleObj()
	{}
	void SCSelectionCircleObj::Init()
	{
		Super::Init();

		renderer_ = AddComponent<SCImageRenderer>();
		renderer_->SetMesh(SCResourceManager::GetInst().GetImageMesh());
	}
	void SCSelectionCircleObj::ApplySelection(const SCSim::SpriteTypeData& sprite_type_data, uint32_t depth_key, SelectionColorGroup color_group)
	{
		// 부모 = SCSpriteObj (SyncSprites에서 SetParent). 원작: sprite->position + (0, vpos)
		// z는 부모(kSpriteDefaultZ)를 따르므로 로컬 0
		const float2 offset = ScIntToWorld(0, sprite_type_data.selection_circle_vpos);
		const float3 local_pos = { offset.x, offset.y, 0.0f };
		engine::Transform* transform = GetTransform();
		if (transform->GetLocalPosition() != local_pos)
		{
			transform->SetLocalPosition(local_pos);
		}

		ASSERT(static_cast<uint32_t>(color_group) < static_cast<uint32_t>(kPaletteTSelectCount / 8));
		ASSERT(0 <= sprite_type_data.selection_circle && sprite_type_data.selection_circle < SCSim::kSelectionCircleSizeCount);
		SCSim::ImageData img_data = {};
		img_data.image_type = SCSim::kImageTypeSelectionCircleBase + sprite_type_data.selection_circle;
		img_data.frame = 0;
		img_data.modifier = static_cast<int32_t>(SCSim::ImageModifier::SelectionCircle);

		renderer_->ApplySnapshot(img_data, SCImageParam{ .depth_key = depth_key, .player_color_idx = static_cast<uint32_t>(color_group) });
	}
}