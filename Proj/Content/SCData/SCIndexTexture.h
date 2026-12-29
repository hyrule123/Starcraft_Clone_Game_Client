#pragma once
#include <Engine/Core/CoreMinimal.h>
#include <Engine/Core/DX11.h>
#include <Engine/Core/Math.h>

#include <memory>
#include <span>

namespace engine
{
	class Texture2D;
}

namespace sc
{
	// 인덱스 텍스처(정수 포맷, 밉맵 없음, 이뮤터블) 생성. 화면 UI의 콘솔·아이콘·폰트에 사용. 실패 시 nullptr
	// pixels는 여백 없이 연속된 행이며, 크기가 size와 format에 맞지 않으면 실패
	[[nodiscard]] std::shared_ptr<engine::Texture2D> CreateIndexTexture(uint2 size, DXGI_FORMAT format, uint32_t bytes_per_pixel, std::span<const uint8_t> pixels);
}
