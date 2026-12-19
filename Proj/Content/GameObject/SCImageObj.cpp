#include "Content/pch.h"
#include "SCImageObj.h"

#include <Engine/Game/Component/Transform.h>

#include <SCSimulator/Include/SCSimulatorAPI.h>

#include <Content/Component/SCImageRenderer.h>

#include <Content/SCData/SCResourceManager.h>

#include <limits>

namespace sc
{
	SCImageObj::SCImageObj()
		: Super(SCImageObj::kClassConcreteName)
	{}

	SCImageObj::~SCImageObj()
	{}
	void SCImageObj::Init()
	{
		Super::Init();

		// Renderer 부착
		renderer_ = AddComponent<SCImageRenderer>();

		// Mesh는 불변
		renderer_->SetMesh(SCResourceManager::GetInst().GetImageMesh());
	}
	void SCImageObj::ApplySnapshot(const SCSim::ImageData& snapshot, const SCImageParam& img_param, int32_t resolved_modifier)
	{
		// 부모 = SCSpriteObj -> Sprite로부터 오프셋 위치 변경
		// Z값: 부모인 SCSpriteObj에 로컬로 영향을 받음(kSpriteDefaultZ = 0.5f)
		const float3 local_offset_new = { static_cast<float>(snapshot.offset_x), static_cast<float>(-snapshot.offset_y), 0.0f };
		engine::Transform* transform = GetTransform();
		const float3 local_offset_old = transform->GetLocalPosition();

		if (local_offset_new != local_offset_old)
		{
			transform->SetLocalPosition(local_offset_new);
		}

		SCSim::ImageData img_data = snapshot;
		img_data.modifier = resolved_modifier;	// 시점 변환을 거친 modifier로 덮어쓰기
		
		// image_data의 변경 사항을 기준으로 데이터 변경
		renderer_->ApplySnapshot(img_data, img_param);

		// 시뮬레이션 원본 캐싱 (변환값은 렌더러가 따로 캐싱)
		image_data_ = snapshot;
	}
}