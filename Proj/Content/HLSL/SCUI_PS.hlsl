#include <Engine/HLSL/UIPass/UIPass.hlsli>

#include <Content/HLSL/SCCommon.hlsli>

// UIPass용 팔레트 PS: WPE 인덱스 텍스처 → 색
Texture2D<uint> g_ui_index_texture : register(REG_T_UI_TEXTURE);
Buffer<float4> g_wpe : register(REG_T_SC_WPE_PALETTE); // R8G8B8A8_UNORM, 256개

float4 main(UIVSOutput input) : SV_TARGET
{
	// 인덱스는 보간하면 다른 색이 되므로 Sample 대신 Load
	const int2 texel = int2(floor(input.texel_pos));
	const uint index = g_ui_index_texture.Load(int3(texel, 0));

	// 0번 = 투명
	if (index == 0)
	{
		discard;
	}

	// WPE 네 번째 바이트는 패딩이라 알파로 쓰지 않음
	return float4(g_wpe[index].rgb, 1.0f) * input.color;
}