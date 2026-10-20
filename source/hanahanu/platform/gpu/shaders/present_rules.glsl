// The presentation of the game's image (scaled into the viewport the backend set) with the filters and the screen
// shaders (our own; docs/rendering.md "Screen shaders"), and the message overlay over it; shared by the opengl backends
// (embedded at configure time) and the vulkan backend (vulkan_present.frag, #include).
// The including shader declares the samplers uImage (the game's image, row 0 at the top; sampled with the filter's
// nearest or linear sampling) and uOverlay (alpha), and defines the parameters:
//   PRESENT_SIZE (vec2: the image's size), PRESENT_PIXEL_ART (int: the pixel art filter), PRESENT_SHADER (int: 0 none,
//   1 scanlines, 2 CRT, 3 Scale2x), PRESENT_OVERLAY_ON (int)

vec3 fetchTexel(ivec2 position)
{
	return texelFetch(uImage, clamp(position, ivec2(0), ivec2(PRESENT_SIZE) - 1), 0).rgb;
}

// The filters: nearest / linear by the sampler; pixel art: flat within a texel, blended over one screen pixel at its
// edges (with linear sampling), so uneven scales keep even pixel sizes without shimmering
vec3 filtered(vec2 uv)
{
	if (PRESENT_PIXEL_ART != 0)
	{
		vec2 texel = uv * PRESENT_SIZE;
		vec2 edge = floor(texel + 0.5);
		vec2 width = max(fwidth(texel), vec2(1e-5));
		texel = edge + clamp((texel - edge) / width, -0.5, 0.5);
		uv = texel / PRESENT_SIZE;
	}
	return texture(uImage, uv).rgb;
}

// Scanlines: each line of the image brightest at its middle, darker towards the gaps between lines
vec3 scanlines(vec2 uv)
{
	vec3 color = filtered(uv);
	float distance = abs(fract(uv.y * PRESENT_SIZE.y) - 0.5) * 2.0;		// 0 in the middle of a line, 1 between lines
	float brightness = mix(1.0, 0.4, distance * distance);
	return min(color * brightness * 1.18, vec3(1.0));
}

// CRT: each line a beam (wider where brighter), the colours blended along it, an aperture grille over the output's
// columns; the maths in linear light
vec3 beamWeight(float distance, vec3 color)
{
	vec3 width = mix(vec3(0.26), vec3(0.44), color);
	return exp(-(distance * distance) / (2.0 * width * width));
}

vec3 crt(vec2 uv, float column)
{
	vec2 position = uv * PRESENT_SIZE - 0.5;		// texel centres at whole numbers
	ivec2 base = ivec2(floor(position));
	vec2 f = position - floor(position);
	float along = smoothstep(0.0, 1.0, f.x);		// a little sharper than linear
	vec3 line0 = mix(pow(fetchTexel(base), vec3(2.4)), pow(fetchTexel(base + ivec2(1, 0)), vec3(2.4)), along);
	vec3 line1 = mix(pow(fetchTexel(base + ivec2(0, 1)), vec3(2.4)), pow(fetchTexel(base + ivec2(1, 1)), vec3(2.4)), along);
	vec3 color = line0 * beamWeight(f.y, line0) + line1 * beamWeight(1.0 - f.y, line1);
	int phase = int(mod(column, 3.0));
	vec3 mask = vec3(0.72);
	mask[phase] = 1.0;
	color *= mask * 1.45;
	return pow(min(color, vec3(1.0)), vec3(1.0 / 2.2));
}

// Scale2x (EPX, Andrea Mazzoleni's rules): each texel as four, a corner taking a neighbour's colour where two
// neighbours agree along a diagonal edge; nearest within the doubled image
vec3 scale2x(vec2 uv)
{
	vec2 texel = uv * PRESENT_SIZE;
	ivec2 c = ivec2(floor(texel));
	vec2 f = fract(texel);
	vec3 e = fetchTexel(c);
	vec3 a = fetchTexel(c + ivec2(0, -1));
	vec3 b = fetchTexel(c + ivec2(1, 0));
	vec3 l = fetchTexel(c + ivec2(-1, 0));
	vec3 d = fetchTexel(c + ivec2(0, 1));
	bool left = f.x < 0.5;
	bool top = f.y < 0.5;
	if (top && left)
		return (l == a && l != d && a != b) ? a : e;
	if (top)
		return (a == b && a != l && b != d) ? b : e;
	if (left)
		return (d == l && d != b && l != a) ? l : e;
	return (b == d && b != a && d != l) ? d : e;
}

// `column`: the output pixel's x (gl_FragCoord.x)
vec4 presentPixel(vec2 uv, float column)
{
	vec3 color;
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
		vec4 overlay = texture(uOverlay, uv);
		color = mix(color, overlay.rgb, overlay.a);
	}
	return vec4(color, 1.0);
}
