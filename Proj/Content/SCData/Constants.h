#pragma once
#include <Engine/Core/CoreTypes.h>
#include <Engine/Core/Math.h>
#include <limits>

#include <Engine/Render/RenderPass/RenderPassTypes.h>

namespace sc
{
	constexpr uint32_t kResolutionWidth = 640;
	constexpr uint32_t kResolutionHeight = 480;

	constexpr float2 kCellSize = float2(32.0f * 2.0f, 32.0f * 2.0f);	//CollisionSystem2D에서 사용하는 Cell Size

	constexpr float kFPS = 23.81f;
	constexpr float kFrameTime = 1.0f / kFPS;
	constexpr float kDegree = 256.0f;	//내부적으로 256단계로 분할

	//Degree Per Second = 40 -> 초당 40 / 256만큼을 회전함
	constexpr float DegreePerSecond(float sc_degree_per_sec)
	{
		return (sc_degree_per_sec / kDegree) * 360.0f * kFrameTime;
	}
	constexpr float RadianPerSecond(float sc_degree_per_sec)
	{
		return (sc_degree_per_sec / kDegree) * engine::kTwoPi * kFrameTime;
	}

	// 원작 확인: 드래그 중 마우스 y가 399에서 멈춤
	constexpr uint32_t kGameViewHeight = 400;

	// 카메라를 맨 아래로 내렸을 때 맵의 끝이 오는 화면 높이 (콘솔 가운데의 가장 낮은 틈 바로 아래)
	// 원작 확인: 맵의 마지막 줄이 화면 y 375에 옴
	constexpr uint32_t kCameraViewHeight = 376;

	constexpr ::engine::render_pass::ID kSCOpaquePassID = ::engine::render_pass::ID::Custom0;
	constexpr ::engine::render_pass::ID kSCEffectPassID = ::engine::render_pass::ID::Custom1;
	constexpr ::engine::render_pass::ID kScBlitPass = ::engine::render_pass::ID::Custom2;

}