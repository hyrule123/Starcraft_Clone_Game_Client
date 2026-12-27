#include "Content/pch.h"
#include "MiscTestScript.h"

#include <Engine/Manager/InputManager.h>

#include <Engine/Game/GameObject.h>

#include <Content/Scene/MainGameScene.h>

#include <SCSimulator/Include/SCSimulatorAPI.h>

namespace sc
{
	MiscTestScript::MiscTestScript()
		: Super(MiscTestScript::kClassConcreteName)
	{}
	MiscTestScript::~MiscTestScript()
	{}
	void MiscTestScript::Update()
	{
		Super::Update();

		if (engine::InputManager::GetInst().GetKeyDown(engine::KeyCode::kN))
		{
			MainGameScene* scene = dynamic_cast<MainGameScene*>(GetOwnerGameObject()->GetOwnerScene());
			if (!scene) 
			{ 
				DEBUG_LOG("Failed to cast to MainGameScene"); 
				return;
			}

			SCSim::Context* ctx = scene->GetSCSimContext();
			ASSERT(ctx);

			uint32_t unit_id = SCSim_Debug_CreateUnit(ctx, SCSim::UnitType::TerranScienceVessel, SCSim::Player::_1, 2048, 2048);

			if (unit_id == SCSim::kInvalidUnitId)
			{
				DEBUG_LOG("SCSim_Debug_CreateUnit failed: {}", SCSim_GetLastError());
			}
			else
			{
				DEBUG_LOG("Created TerranScienceVessel with ID: {}", unit_id);
			}

			return;
		}
	}
}