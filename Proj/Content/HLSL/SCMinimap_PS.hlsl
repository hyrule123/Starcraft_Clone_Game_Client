#include <Engine/HLSL/UIPass/UIPass.hlsli>

#include <Content/HLSL/SCCommon.hlsli>

// UIPass용 미니맵 PS: WPE 인덱스 버퍼 → 색
// user_data = 한 행의 픽셀 수
Buffer<uint> g_minimap_pixels : register(REG_T_UI_TEXTURE); // R8_UINT
Buffer<float4> g_wpe : register(REG_T_SC_WPE_PALETTE); // R8G8B8A8_UNORM, 256개

float4 main(UIVSOutput input) : SV_TARGET
{
	const uint2 texel = uint2(floor(input.texel_pos)); // 사각형 범위 안이라 음수 없음
	const uint index = g_minimap_pixels[texel.y * input.user_data + texel.x];

	// SCUI_PS와 달리 0번도 불투명 (지형 색으로 쓰일 수 있음)
	// WPE 네 번째 바이트는 패딩이라 알파로 쓰지 않음
	return float4(g_wpe[index].rgb, 1.0f) * input.color;
}