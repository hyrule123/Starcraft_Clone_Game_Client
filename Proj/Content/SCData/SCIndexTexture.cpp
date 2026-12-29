#include "Content/pch.h"
#include "SCIndexTexture.h"

#include <Engine/Core/Debug.h>

#include <Engine/Resource/GPU/Buffer/Texture2D.h>

namespace sc
{
	std::shared_ptr<engine::Texture2D> CreateIndexTexture(uint2 size, DXGI_FORMAT format, uint32_t bytes_per_pixel, std::span<const uint8_t> pixels)
	{
		using namespace engine;

		const uint32_t row_pitch = size.x * bytes_per_pixel;
		if (pixels.empty() || pixels.size() != static_cast<size_t>(row_pitch) * size.y)
		{
			ERR_MSG("CreateIndexTexture: 데이터 크기 불일치 ({}x{}, {} bytes/px, data {})", size.x, size.y, bytes_per_pixel, pixels.size());
			return nullptr;
		}

		D3D11_TEXTURE2D_DESC desc = {};
		desc.Width = size.x;
		desc.Height = size.y;
		desc.MipLevels = 1;
		desc.ArraySize = 1;
		desc.Format = format;
		desc.SampleDesc.Count = 1;
		desc.Usage = D3D11_USAGE_IMMUTABLE;
		desc.BindFlags = D3D11_BIND_SHADER_RESOURCE;

		D3D11_SUBRESOURCE_DATA init_data = {};
		init_data.pSysMem = pixels.data();
		init_data.SysMemPitch = row_pitch;

		std::shared_ptr<Texture2D> texture = EntityManager::CreateEntity<Texture2D>();
		if (!texture->CreateTexture2D(&desc, &init_data))
		{
			ERR_MSG("CreateIndexTexture: 텍스처 생성 실패 ({}x{})", size.x, size.y);
			return nullptr;
		}
		return texture;
	}
}
