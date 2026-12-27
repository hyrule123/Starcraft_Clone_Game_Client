#include "Content/pch.h"
#include "SCHudSystem.h"

#include <Engine/Core/Debug.h>

#include <Engine/Manager/RenderManager.h>
#include <Engine/Manager/ResourceManager.h>

#include <Engine/Render/RenderPass/UIPass.h>

#include <Engine/Resource/GPU/Buffer/Texture2D.h>
#include <Engine/Resource/GPU/Shader/PixelShader.h>

#include <Content/SCData/Constants.h>
#include <Content/SCData/Format/MPQ/MPQFileSystem.h>
#include <Content/SCData/Format/PcxFile.h>

namespace sc
{
	SCHudSystem::SCHudSystem()
	{}

	SCHudSystem::~SCHudSystem()
	{}

	bool SCHudSystem::Init(const MPQFileSystem& mpq_fs)
	{
		using namespace engine;

		palette_ps_ = ResourceManager::GetInst().Load<PixelShader>("Shader/SCUI_PS.cso");
		if (palette_ps_ == nullptr)
		{
			ERR_MSG("SCHudSystem: SCUI_PS 로드 실패");
			return false;
		}

		// TODO: 로컬 플레이어 종족에 맞는 콘솔 선택 (tconsole / zconsole / pconsole). PlayerData에 종족 추가 후
		console_texture_ = LoadIndexTexture(mpq_fs, L"game\\tconsole.pcx");
		if (console_texture_ == nullptr)
		{
			return false;
		}

		// 콘솔 이미지는 화면 전체 크기로 만들어져 있음 (위쪽은 투명)
		if (console_texture_->GetWidth() != static_cast<uint32_t>(kResolutionWidth) ||
			console_texture_->GetHeight() != static_cast<uint32_t>(kResolutionHeight))
		{
			ERR_MSG("SCHudSystem: 콘솔 이미지 크기가 화면과 다름 ({}x{})", console_texture_->GetWidth(), console_texture_->GetHeight());
			return false;
		}

		return true;
	}

	void SCHudSystem::Draw() const
	{
		using namespace engine;

		ASSERT(console_texture_ != nullptr && palette_ps_ != nullptr);

		UIPass& ui_pass = RenderManager::GetInst().GetUIPass();

		UIQuad console = {};
		console.src_rect = float4(0.0f, 0.0f, static_cast<float>(console_texture_->GetWidth()), static_cast<float>(console_texture_->GetHeight()));
		console.dest_rect = console.src_rect;	// 원작 좌표와 1:1
		console.color = PackUIColor(255, 255, 255);
		ui_pass.Push(console, console_texture_, palette_ps_);
	}

	std::shared_ptr<engine::Texture2D> SCHudSystem::LoadIndexTexture(const MPQFileSystem& mpq_fs, const std::filesystem::path& pcx_path) const
	{
		using namespace engine;

		const auto file = mpq_fs.ReadFile(pcx_path);
		if (!file.has_value())
		{
			ERR_MSG("SCHudSystem: 파일을 읽지 못함 [{}]", pcx_path.string());
			return nullptr;
		}

		PcxFile pcx;
		if (!pcx.Load(*file))
		{
			ERR_MSG("SCHudSystem: PCX 디코딩 실패 [{}]", pcx_path.string());
			return nullptr;
		}

		D3D11_TEXTURE2D_DESC desc = {};
		desc.Width = pcx.width();
		desc.Height = pcx.height();
		desc.MipLevels = 1;
		desc.ArraySize = 1;
		desc.Format = DXGI_FORMAT_R8_UINT;
		desc.SampleDesc.Count = 1;
		desc.Usage = D3D11_USAGE_IMMUTABLE;
		desc.BindFlags = D3D11_BIND_SHADER_RESOURCE;

		D3D11_SUBRESOURCE_DATA init_data = {};
		init_data.pSysMem = pcx.pixels().data();
		init_data.SysMemPitch = pcx.width();

		std::shared_ptr<Texture2D> texture = EntityManager::CreateEntity<Texture2D>();
		if (!texture->CreateTexture2D(&desc, &init_data))
		{
			ERR_MSG("SCHudSystem: 텍스처 생성 실패 [{}]", pcx_path.string());
			return nullptr;
		}
		return texture;
	}
}