#include "Content/pch.h"
#include "MiscTestScript.h"

#include <Engine/Manager/InputManager.h>
#include <Engine/Manager/RenderManager.h>

#include <Engine/Resource/GPU/Buffer/Texture2D.h>

#include <Engine/Game/GameObject.h>

#include <Engine/Render/RenderPass/UIPass.h>

#include <Content/Scene/MainGameScene.h>

#include <Content/SCData/Constants.h>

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

		PushTestUI();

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

	void MiscTestScript::PushTestUI()
	{
		using namespace engine;

		if (ui_test_texture_ == nullptr)
		{
			// 2x2 텍스처: 빨강 초록 / 파랑 투명
			const uint32_t pixels[4] =
			{
				PackUIColor(255, 0, 0), PackUIColor(0, 255, 0),
				PackUIColor(0, 0, 255), PackUIColor(0, 0, 0, 0)
			};

			D3D11_TEXTURE2D_DESC desc = {};
			desc.Width = 2;
			desc.Height = 2;
			desc.MipLevels = 1;
			desc.ArraySize = 1;
			desc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
			desc.SampleDesc.Count = 1;
			desc.Usage = D3D11_USAGE_IMMUTABLE;
			desc.BindFlags = D3D11_BIND_SHADER_RESOURCE;

			D3D11_SUBRESOURCE_DATA init_data = {};
			init_data.pSysMem = pixels;
			init_data.SysMemPitch = sizeof(uint32_t) * 2;

			ui_test_texture_ = EntityManager::CreateEntity<Texture2D>();
			CHECK(ui_test_texture_->CreateTexture2D(&desc, &init_data));
		}

		UIPass& ui_pass = RenderManager::GetInst().GetUIPass();

		const auto push_color = [&ui_pass](float x, float y, float w, float h, uint32_t color)
			{
				UIQuad quad = {};
				quad.dest_rect = float4(x, y, w, h);
				quad.color = color;
				ui_pass.Push(quad);
			};

		// 1. 좌표: 화면 네 모서리에 딱 붙은 16x16
		const float right = static_cast<float>(sc::kResolutionWidth) - 16.0f;
		const float bottom = static_cast<float>(sc::kResolutionHeight) - 16.0f;
		push_color(0.0f, 0.0f, 16.0f, 16.0f, PackUIColor(255, 0, 0));		// 왼쪽 위: 빨강
		push_color(right, 0.0f, 16.0f, 16.0f, PackUIColor(0, 255, 0));		// 오른쪽 위: 초록
		push_color(0.0f, bottom, 16.0f, 16.0f, PackUIColor(0, 0, 255));		// 왼쪽 아래: 파랑
		push_color(right, bottom, 16.0f, 16.0f, PackUIColor(255, 255, 0));	// 오른쪽 아래: 노랑

		// 2. 순서와 반투명: 뒤에 제출한 것이 위
		push_color(40.0f, 40.0f, 64.0f, 64.0f, PackUIColor(255, 0, 0));
		push_color(72.0f, 72.0f, 64.0f, 64.0f, PackUIColor(0, 0, 255, 128));

		// 3. 텍스처 전체, 텍스처 일부(오른쪽 위 1텍셀 = 초록), 텍스처 뒤의 단색
		UIQuad quad = {};
		quad.color = PackUIColor(255, 255, 255);
		quad.dest_rect = float4(160.0f, 40.0f, 64.0f, 64.0f);
		quad.src_rect = float4(0.0f, 0.0f, 2.0f, 2.0f);
		ui_pass.Push(quad, ui_test_texture_);

		quad.dest_rect = float4(240.0f, 40.0f, 64.0f, 64.0f);
		quad.src_rect = float4(1.0f, 0.0f, 1.0f, 1.0f);
		ui_pass.Push(quad, ui_test_texture_);

		push_color(320.0f, 40.0f, 64.0f, 64.0f, PackUIColor(255, 255, 255));
	}
}