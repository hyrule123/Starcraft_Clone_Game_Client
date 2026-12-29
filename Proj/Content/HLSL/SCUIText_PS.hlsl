#include <Engine/HLSL/UIPass/UIPass.hlsli>

#include <Content/HLSL/SCCommon.hlsli>

// UIPass용 텍스트 PS: 폰트 픽셀 값(0~7) → tfontgam → WPE → 색
// user_data = 색 번호 (SCTextColor)
Texture2D<uint> g_font_atlas : register(REG_T_UI_TEXTURE);
Buffer<uint> g_common_palettes : register(REG_T_SC_COMMON_PALETTES);
Buffer<float4> g_wpe : register(REG_T_SC_WPE_PALETTE); // R8G8B8A8_UNORM, 256개

float4 main(UIVSOutput input) : SV_TARGET
{
	const int2 texel = int2(floor(input.texel_pos));
	const uint value = g_font_atlas.Load(int3(texel, 0));

	// 0번 = 투명
	if (value == 0)
	{
		discard;
	}

	const uint index = g_common_palettes[kPaletteTFontGamOffset + input.user_data * 8 + value];

	// WPE 네 번째 바이트는 패딩이라 알파로 쓰지 않음
	return float4(g_wpe[index].rgb, 1.0f) * input.color;
}
