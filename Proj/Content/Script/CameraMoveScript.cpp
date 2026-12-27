#include "Content/pch.h"
#include "CameraMoveScript.h"

#include <Engine/Manager/InputManager.h>
#include <Engine/Manager/TimeManager.h>
#include <Engine/Core/EngineMain.h>

#include <Engine/Game/GameObject.h>
#include <Engine/Game/Component/Transform.h>
#include <Engine/Game/Component/Camera.h>

#include <Engine/Core/Debug.h>

#include <Content/SCData/Constants.h>

#include <Content/SCData/Image/SCSpriteCommon.h>

namespace sc
{
	CameraMoveScript::CameraMoveScript()
		: Super(CameraMoveScript::kClassConcreteName)
		, speed_(500.0f)
		, pos_update_interval_(1.0f)
		, view_size_{ static_cast<float>(sc::kResolutionWidth), static_cast<float>(sc::kResolutionHeight) }
	{}
	CameraMoveScript::~CameraMoveScript()
	{}

	void CameraMoveScript::Awake()
	{
		Super::Awake();

		engine::Camera* cam = GetComponent<engine::Camera>();
		ASSERT(cam);
		cam_ = cam;

		if (sc_clamp_bounds_.IsValid())
		{
			sc_cam_pos_ = sc_clamp_bounds_.GetCenter();
		}
	}

	void CameraMoveScript::Update()
	{
		using namespace engine;

		Super::Update();

		const float delta_time = TimeManager::GetInst().GetDeltaTime();
		if (is_move_locked_ == false)
		{
			float2 move_dir = float2::Zero;
			if (InputManager::GetInst().GetKey(KeyCode::kUp)) { move_dir.y -= 1.0f; }
			if (InputManager::GetInst().GetKey(KeyCode::kDown)) { move_dir.y += 1.0f; }
			if (InputManager::GetInst().GetKey(KeyCode::kLeft)) { move_dir.x -= 1.0f; }
			if (InputManager::GetInst().GetKey(KeyCode::kRight)) { move_dir.x += 1.0f; }
			if (move_dir != float2::Zero)
			{
				move_dir.Normalize();

				sc_cam_pos_ += float2(move_dir * speed_ * delta_time);
			}
		}

		ClampCameraPosition();

		Transform* tr = GetComponent<Transform>();
		ASSERT(tr);
		const float3 local_pos = tr->GetLocalPosition();
		const float2 dx_cam_pos = ScToWorld(std::round(sc_cam_pos_.x), std::round(sc_cam_pos_.y));
		tr->SetLocalPosition(float3(dx_cam_pos.x, dx_cam_pos.y, local_pos.z));

		pos_update_timer_ += delta_time;
		if(pos_update_timer_ >= pos_update_interval_)
		{
			pos_update_timer_ = 0.0f;
			//DEBUG_LOG("Camera Position: {}, {}, {}", dx_cam_pos.x, dx_cam_pos.y, local_pos.z);
		}
	}

	int2 CameraMoveScript::WindowToScreen(int2 window_pos)
	{
		const uint32_t window_w = engine::EngineMain::GetInst().GetScreenWidth();
		const uint32_t window_h = engine::EngineMain::GetInst().GetScreenHeight();
		ASSERT(window_w > 0 && window_h > 0);

		// 캡처 중 창 밖 좌표 → 클라이언트 영역으로 클램프 (원작은 커서가 화면 밖으로 나갈 수 없음)
		window_pos.x = std::clamp(window_pos.x, 0, static_cast<int32_t>(window_w) - 1);
		window_pos.y = std::clamp(window_pos.y, 0, static_cast<int32_t>(window_h) - 1);

		// 창 픽셀 → 원작 화면 픽셀 (Present가 kResolution을 창 전체로 늘리는 전제, 레터박스 없음)
		// 클램프 후라 항상 0 이상이므로 정수 나눗셈이 곧 내림
		return int2{
			window_pos.x * static_cast<int32_t>(kResolutionWidth) / static_cast<int32_t>(window_w),
			window_pos.y * static_cast<int32_t>(kResolutionHeight) / static_cast<int32_t>(window_h)
		};
	}

	int2 CameraMoveScript::ScreenToSc(int2 screen_pos) const
	{
		// SC 좌표계와 screen 좌표계(lt-rb)는 방향이 같음
		const float2 top_left = GetViewTopLeft();
		int32_t sc_x = static_cast<int32_t>(std::floor(top_left.x)) + screen_pos.x;
		int32_t sc_y = static_cast<int32_t>(std::floor(top_left.y)) + screen_pos.y;

		// 맵 범위로 클램프 (뷰보다 작은 맵의 바깥 영역). 범위 미설정 시 그대로
		if (sc_clamp_bounds_.IsValid())
		{
			sc_x = std::clamp(sc_x, static_cast<int32_t>(sc_clamp_bounds_.min.x), static_cast<int32_t>(sc_clamp_bounds_.max.x) - 1);
			sc_y = std::clamp(sc_y, static_cast<int32_t>(sc_clamp_bounds_.min.y), static_cast<int32_t>(sc_clamp_bounds_.max.y) - 1);
		}

		return int2{ sc_x, sc_y };
	}

	// 실제로 그려진 카메라 중심(Update와 동일하게 반올림) 기준 뷰 좌상단 (SC 좌표)
	float2 CameraMoveScript::GetViewTopLeft() const
	{
		return float2{ std::round(sc_cam_pos_.x) - (view_size_.x * 0.5f), std::round(sc_cam_pos_.y) - (view_size_.y * 0.5f) };
	}

	void CameraMoveScript::ClampCameraPosition()
	{
		using namespace engine;

		if (sc_clamp_bounds_.IsValid() == false) { return; }

		const float2 bounds_size = sc_clamp_bounds_.GetSize();
		if (bounds_size.x < view_size_.x)
		{
			sc_cam_pos_.x = sc_clamp_bounds_.min.x + (bounds_size.x * 0.5f);
		}
		else
		{
			const float l = sc_clamp_bounds_.min.x + (view_size_.x * 0.5f);
			const float r = sc_clamp_bounds_.max.x - (view_size_.x * 0.5f);
			sc_cam_pos_.x = std::clamp(sc_cam_pos_.x, l, r);
		}

		// 세로는 콘솔에 가려지지 않는 높이만 맵 안에 있으면 됨
		// 카메라 중심은 화면 전체(480) 기준이므로, 맵 끝까지의 거리는 전체 높이의 절반이 아님
		constexpr float kCameraViewH = static_cast<float>(kCameraViewHeight);
		const float half_view_h = view_size_.y * 0.5f;
		if (bounds_size.y < kCameraViewH)
		{
			sc_cam_pos_.y = sc_clamp_bounds_.min.y + half_view_h - ((kCameraViewH - bounds_size.y) * 0.5f);
		}
		else
		{
			const float t = sc_clamp_bounds_.min.y + half_view_h;
			const float b = sc_clamp_bounds_.max.y - kCameraViewH + half_view_h;
			sc_cam_pos_.y = std::clamp(sc_cam_pos_.y, t, b);
		}
	}
}