// The Direct3D backends' copy of present_rules.glsl in HLSL (the same rules, kept in step with it: change both): the
// game's image scaled into the viewport with the filters and the screen shaders, the message overlay over it.
// Embedded at configure time; the including shader declares uImage (row 0 at the top, for Load) and the functions
// sampleImage / sampleOverlay (uv; the filter's nearest or linear sampling), and defines PRESENT_SIZE (float2), PRESENT_PIXEL_ART,
// PRESENT_SHADER (0 none, 1 scanlines, 2 CRT, 3 Scale2x) and PRESENT_OVERLAY_ON (int).

float3 fetchTexel(int2 position)
{
	return uImage.Load(int3(clamp(position, int2(0, 0), int2(PRESENT_SIZE) - 1), 0)).rgb;
}

// The filters: nearest / linear by the sampler; pixel art: flat within a texel, blended over one screen pixel at its
// edges (with linear sampling)
float3 filtered(float2 uv)
{
	if (PRESENT_PIXEL_ART != 0)
	{
		float2 texel = uv * PRESENT_SIZE;
		float2 edge = floor(texel + 0.5);
		float2 width = max(fwidth(texel), float2(1e-5, 1e-5));
		texel = edge + clamp((texel - edge) / width, -0.5, 0.5);
		uv = texel / PRESENT_SIZE;
	}
	return sampleImage(uv).rgb;
}

// Scanlines: each line of the image brightest at its middle, darker towards the gaps between lines
float3 scanlines(float2 uv)
{
	float3 color = filtered(uv);
	float distance = abs(frac(uv.y * PRESENT_SIZE.y) - 0.5) * 2.0;
	float brightness = lerp(1.0, 0.4, distance * distance);
	return min(color * brightness * 1.18, float3(1.0, 1.0, 1.0));
}

// CRT: each line a beam (wider where brighter), the colours blended along it, an aperture grille over the output's
// columns; the maths in linear light
float3 beamWeight(float distance, float3 color)
{
	float3 width = lerp((float3)0.26, (float3)0.44, color);
	return exp(-(distance * distance) / (2.0 * width * width));
}

float3 crt(float2 uv, float column)
{
	float2 position = uv * PRESENT_SIZE - 0.5;
	int2 base = int2(floor(position));
	float2 f = position - floor(position);
	float along = smoothstep(0.0, 1.0, f.x);
	// (abs: texels are never negative; FXC wants it for pow)
	float3 line0 = lerp(pow(abs(fetchTexel(base)), (float3)2.4), pow(abs(fetchTexel(base + int2(1, 0))), (float3)2.4), along);
	float3 line1 = lerp(pow(abs(fetchTexel(base + int2(0, 1))), (float3)2.4), pow(abs(fetchTexel(base + int2(1, 1))), (float3)2.4), along);
	float3 color = line0 * beamWeight(f.y, line0) + line1 * beamWeight(1.0 - f.y, line1);
	int phase = int(fmod(column, 3.0));
	float3 mask = float3(phase == 0 ? 1.0 : 0.72, phase == 1 ? 1.0 : 0.72, phase == 2 ? 1.0 : 0.72);	// (FXC: no dynamic index)
	color *= mask * 1.45;
	return pow(abs(min(color, (float3)1.0)), (float3)(1.0 / 2.2));
}

// Scale2x (EPX, Andrea Mazzoleni's rules)
float3 scale2x(float2 uv)
{
	float2 texel = uv * PRESENT_SIZE;
	int2 c = int2(floor(texel));
	float2 f = frac(texel);
	float3 e = fetchTexel(c);
	float3 a = fetchTexel(c + int2(0, -1));
	float3 b = fetchTexel(c + int2(1, 0));
	float3 l = fetchTexel(c + int2(-1, 0));
	float3 d = fetchTexel(c + int2(0, 1));
	bool left = f.x < 0.5;
	bool top = f.y < 0.5;
	if (top && left)
		return (all(l == a) && any(l != d) && any(a != b)) ? a : e;
	if (top)
		return (all(a == b) && any(a != l) && any(b != d)) ? b : e;
	if (left)
		return (all(d == l) && any(d != b) && any(l != a)) ? l : e;
	return (all(b == d) && any(b != a) && any(d != l)) ? d : e;
}

// `column`: the output pixel's x (SV_Position.x)
float4 presentPixel(float2 uv, float column)
{
	float3 color;
	if (PRESENT_SHADER == 1)
		color = scanlines(uv);
	else if (PRESENT_SHADER == 2)
		color = crt(uv, column);
	else if (PRESENT_SHADER == 3)
		color = scale2x(uv);
	else
		color = filtered(uv);
	if (PRESENT_OVERLAY_ON != 0)
	{
		float4 overlay = sampleOverlay(uv);
		color = lerp(color, overlay.rgb, overlay.a);
	}
	return float4(color, 1.0);
}
