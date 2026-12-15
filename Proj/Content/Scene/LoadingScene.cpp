#include "Content/pch.h"
#include "LoadingScene.h"

#include <Engine/Manager/SceneManager.h>

#include <Engine/Manager/ResourceManager.h>
#include <Engine/Manager/TimeManager.h>

#include <Engine/Game/GameObject.h>
#include <Engine/Game/Component/Camera.h>
#include <Engine/Game/Component/SpriteRenderer.h>
#include <Engine/Game/Component/Transform.h>

#include <Engine/Resource/GPU/Material.h>
#include <Engine/Resource/GPU/Buffer/Texture2DArray.h>

#include <cmath>

namespace sc
{
	// 메인 스레드 동작 확인용 이미지
	engine::weak_handle_ptr<engine::Transform> image_transform_ = {};
	float elapsed_time_ = {};

	LoadingScene::LoadingScene(std::function<std::unique_ptr<engine::Scene>()> create_scene_func)
		: Super(LoadingScene::kClassConcreteName)
		, create_scene_func_(std::move(create_scene_func))
	{}

	LoadingScene::~LoadingScene()
	{}

	std::unique_ptr<LoadingScene> LoadingScene::CreateByName(engine::HashedString scene_name)
	{
		return engine::EntityManager::CreateEntity<LoadingScene>(
			[scene_name = std::move(scene_name)]()
			{
				return engine::EntityManager::GetInst().CreateEntityAs<engine::Scene>(scene_name);
			});
	}

	void LoadingScene::Init()
	{
		Super::Init();

		DEBUG_LOG("LoadingScene: Init() called. Preparing to load scene.");
	}

	void LoadingScene::OnActivate()
	{
		Super::OnActivate();

		CHECK_F(create_scene_func_ != nullptr, "LoadingScene: create_scene_func is null");

		{
			using namespace engine;

			// Camera
			GameObject* cam_obj = AddGameObject<GameObject>();
			cam_obj->GetTransform()->SetLocalPosition(float3(0.0f, 0.0f, -10.0f));
			SetMainCamera(cam_obj->AddComponent<Camera>());

			// Sprite 셰이더는 Texture2DArray를 받으므로 1x1로 Slice
			std::shared_ptr<Texture2DArray> tex = ResourceManager::GetInst().LoadUncached<Texture2DArray>("Texture2D/Magenta.png");
			CHECK_F(tex != nullptr, "LoadingScene: failed to load image");
			CHECK_F(tex->Slice(1, 1), "LoadingScene: failed to slice image");

			// 공용 머티리얼을 건드리지 않도록 복제
			std::shared_ptr<Material> mtrl = ResourceManager::GetInst().Find<Material>("Material_Sprite")->Clone();
			mtrl->SetTexture(ShaderStage::Pixel, REG_T_BASE_COLOR, tex);

			GameObject* img_obj = AddGameObject<GameObject>();
			img_obj->AddComponent<SpriteRenderer>()->SetMaterial(0, mtrl);
			img_obj->GetTransform()->SetLocalScale(float3(128.0f, 128.0f, 1.0f));
			image_transform_ = img_obj->GetTransform();
		}

		worker_ = std::jthread([this]()
			{
				const HRESULT com_result = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
				CHECK_F(SUCCEEDED(com_result), "CoInitializeEx failed: 0x{:08X}", static_cast<uint32_t>(com_result));

				loaded_scene_ = create_scene_func_();

				CoUninitialize();
				is_done_.store(true, std::memory_order_release);
			});
	}

	void LoadingScene::OnFrameStart()
	{
		Super::OnFrameStart();

		elapsed_time_ += engine::TimeManager::GetInst().GetDeltaTime();
		if (engine::Transform* tr = image_transform_.get())
		{
			tr->SetLocalPosition(float3(std::sin(elapsed_time_ * 3.0f) * 200.0f, 0.0f, 0.0f));
			tr->SetLocalRotationEuler(0.0f, 0.0f, elapsed_time_ * 3.0f);
		}

		if (false == is_done_.load(std::memory_order_acquire))
		{
			return;
		}
		worker_.join();

		CHECK_F(loaded_scene_ != nullptr, "LoadingScene: failed to create scene");
		engine::SceneManager::GetInst().ChangeScene(std::move(loaded_scene_));
	}

	void LoadingScene::OnShutdown()
	{
		// 로딩 중 종료: 워커가 끝날 때까지 대기 (완성된 씬은 소멸자에서 메인 스레드가 파괴)
		if (worker_.joinable())
		{
			worker_.join();
		}
		Super::OnShutdown();
	}

}