// Desktop Duplication's floating-point surface is linear scRGB. The replay
// encoder expects the same SDR BGRA values as the ordinary desktop path.
Texture2D<float4> desktop : register(t0);

float4 fullscreen(uint vertex : SV_VertexID) : SV_Position
{
    return float4(vertex == 1 ? 3.0 : -1.0, vertex == 2 ? -3.0 : 1.0, 0, 1);
}

float4 convert(float4 position : SV_Position) : SV_Target
{
    float3 rgb = max(0.0, desktop.Load(int3(position.xy, 0)).rgb);
    // Keep SDR midtones intact. Roll off highlights together to preserve hue.
    float peak = max(rgb.r, max(rgb.g, rgb.b));
    float excess = max(peak - 0.8, 0.0);
    float mapped = 0.8 + excess / (1.0 + 5.0 * excess);
    rgb *= min(1.0, mapped / max(peak, 0.00001));
    float3 encoded = rgb <= 0.0031308 ? 12.92 * rgb : 1.055 * pow(rgb, 1.0 / 2.4) - 0.055;
    return float4(encoded, 1.0);
}
