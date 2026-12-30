#include <Engine/HLSL/UIPass/UIPass.hlsli>

#include <Content/HLSL/SCCommon.hlsli>

// UIPass용 단색 PS: WPE 인덱스 하나 → 색. 텍스처는 사용하지 않음 (nullptr로 제출)
// user_data = WPE 인덱스 (0~255)
Buffer<float4> g_wpe : register(REG_T_SC_WPE_PALETTE); // R8G8B8A8_UNORM, 256개

float4 main(UIVSOutput input) : SV_TARGET
{
	// WPE 네 번째 바이트는 패딩이라 알파로 쓰지 않음
	return float4(g_wpe[input.user_data].rgb, 1.0f) * input.color;
}