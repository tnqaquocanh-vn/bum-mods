// BumReal - natural light and colour for GTA VI (SDR), by Bum. Needs only ReShade.fxh.
//
// It works on the finished picture, after the game's own grade and after CleanView's, so it stays
// gentle: it never lowers the black point, and every step fades out at pure black and pure white.
//   1. light: opens shadows, calms highlights and adds depth, judged on a wide blur of the picture
//   2. colour: in Oklab, so a change of colour does not change brightness; skin is held back
//   3. glow: a little light spills around bright lamps and sky
//   4. dither: hides banding in the sky

#include "ReShade.fxh"

#define GROUP_LIGHT "Anh sang"
#define GROUP_COLOUR "Mau sac"

uniform float Exposure < ui_category = GROUP_LIGHT; ui_type = "slider"; ui_label = "Do sang chung"; ui_min = -0.5; ui_max = 0.5; ui_step = 0.01; > = 0.04;
uniform float Shadows < ui_category = GROUP_LIGHT; ui_type = "slider"; ui_label = "Mo sang vung toi"; ui_min = 0.0; ui_max = 1.0; ui_step = 0.01; > = 0.30;
uniform float Highlights < ui_category = GROUP_LIGHT; ui_type = "slider"; ui_label = "Diu vung qua sang"; ui_min = 0.0; ui_max = 1.0; ui_step = 0.01; > = 0.22;
uniform float Depth < ui_category = GROUP_LIGHT; ui_type = "slider"; ui_label = "Chieu sau canh vat"; ui_min = 0.0; ui_max = 1.0; ui_step = 0.01; > = 0.22;
uniform float Glow < ui_category = GROUP_LIGHT; ui_type = "slider"; ui_label = "Quang sang den va troi"; ui_min = 0.0; ui_max = 1.0; ui_step = 0.01; > = 0.16;
uniform float Film < ui_category = GROUP_LIGHT; ui_type = "slider"; ui_label = "Chat phim (tram, sau)"; ui_min = 0.0; ui_max = 1.0; ui_step = 0.01; > = 0.0;
uniform float Saturation < ui_category = GROUP_COLOUR; ui_type = "slider"; ui_label = "Dam nhat mau"; ui_min = -1.0; ui_max = 1.0; ui_step = 0.01; > = 0.0;
uniform float Earth < ui_category = GROUP_COLOUR; ui_type = "slider"; ui_label = "Cay co tram kieu phim"; ui_min = 0.0; ui_max = 1.0; ui_step = 0.01; > = 0.0;
uniform float Toning < ui_category = GROUP_COLOUR; ui_type = "slider"; ui_label = "Tong am tu nhien (dat, go, la)"; ui_min = 0.0; ui_max = 1.5; ui_step = 0.01; > = 0.0;
uniform float Vibrance < ui_category = GROUP_COLOUR; ui_type = "slider"; ui_label = "Mau tuoi tu nhien"; ui_min = 0.0; ui_max = 1.0; ui_step = 0.01; > = 0.24;
uniform float Foliage < ui_category = GROUP_COLOUR; ui_type = "slider"; ui_label = "Cay co xanh that"; ui_min = 0.0; ui_max = 1.0; ui_step = 0.01; > = 0.35;
uniform float Sky < ui_category = GROUP_COLOUR; ui_type = "slider"; ui_label = "Troi va bien xanh"; ui_min = 0.0; ui_max = 1.0; ui_step = 0.01; > = 0.30;
uniform float Warmth < ui_category = GROUP_COLOUR; ui_type = "slider"; ui_label = "Lanh / am"; ui_min = -1.0; ui_max = 1.0; ui_step = 0.01; > = 0.0;

// What the player adds on top of a look in the F3 panel (control.cpp sets them), -1 to 1.
uniform float PlusLight < hidden = true; nosave = true; > = 0.0;
uniform float PlusContrast < hidden = true; nosave = true; > = 0.0;
uniform float PlusColour < hidden = true; nosave = true; > = 0.0;
uniform float PlusWarmth < hidden = true; nosave = true; > = 0.0;

// 1/8 for the glow, 1/32 for the wide blur. rgb = linear light, a = log2 of its brightness.
texture BumEighthTex { Width = BUFFER_WIDTH / 8; Height = BUFFER_HEIGHT / 8; Format = RGBA16F; };
texture BumGlowTex { Width = BUFFER_WIDTH / 8; Height = BUFFER_HEIGHT / 8; Format = RGBA16F; };
texture BumWideATex { Width = BUFFER_WIDTH / 32; Height = BUFFER_HEIGHT / 32; Format = RGBA16F; };
texture BumSceneTex { Width = 64; Height = 64; Format = R16F; MipLevels = 7; }; // its last level is the whole picture
texture BumWideBTex { Width = BUFFER_WIDTH / 32; Height = BUFFER_HEIGHT / 32; Format = RGBA16F; };
sampler BumScene { Texture = BumSceneTex; };
sampler BumEighth { Texture = BumEighthTex; };
sampler BumGlow { Texture = BumGlowTex; };
sampler BumWideA { Texture = BumWideATex; };
sampler BumWideB { Texture = BumWideBTex; };

float3 ToLinear(float3 c) { return c <= 0.04045 ? c / 12.92 : pow(abs(c + 0.055) / 1.055, 2.4); }
float3 ToDisplay(float3 c) { return c <= 0.0031308 ? c * 12.92 : 1.055 * pow(abs(c), 1.0 / 2.4) - 0.055; }
float Luma(float3 c) { return dot(c, float3(0.2126, 0.7152, 0.0722)); }
float LogLuma(float3 c) { return log2(Luma(c) + 0.001); }

float3 ToOklab(float3 c)
{
	float3 lms = float3(
		dot(c, float3(0.4122214708, 0.5363325363, 0.0514459929)),
		dot(c, float3(0.2119034982, 0.6806995451, 0.1073969566)),
		dot(c, float3(0.0883024619, 0.2817188376, 0.6299787005)));
	lms = pow(max(lms, 0.0), 1.0 / 3.0);
	return float3(
		dot(lms, float3(0.2104542553, 0.7936177850, -0.0040720468)),
		dot(lms, float3(1.9779984951, -2.4285922050, 0.4505937099)),
		dot(lms, float3(0.0259040371, 0.7827717662, -0.8086757660)));
}

float3 FromOklab(float3 lab)
{
	float3 lms = float3(
		dot(lab, float3(1.0, 0.3963377774, 0.2158037573)),
		dot(lab, float3(1.0, -0.1055613458, -0.0638541728)),
		dot(lab, float3(1.0, -0.0894841775, -1.2914855480)));
	lms = lms * lms * lms;
	return float3(
		dot(lms, float3(4.0767416621, -3.3077115913, 0.2309699292)),
		dot(lms, float3(-1.2684380046, 2.6097574011, -0.3413193965)),
		dot(lms, float3(-0.0041960863, -0.7034186147, 1.7076147010)));
}

// 1 at the middle hue, 0 at `width` degrees from it and beyond
float HueMask(float hue, float middle, float width)
{
	float away = abs(hue - middle);
	away = min(away, 360.0 - away);
	return smoothstep(0.0, 1.0, saturate(1.0 - away / width));
}

float4 PS_Eighth(float4 pos : SV_Position, float2 uv : TEXCOORD) : SV_Target
{
	// four bilinear reads, each over 2x2 pixels, spread over the 8x8 block
	float2 px = BUFFER_PIXEL_SIZE * 2.0;
	float3 c = ToLinear(tex2D(ReShade::BackBuffer, uv + px * float2(-1, -1)).rgb)
		+ ToLinear(tex2D(ReShade::BackBuffer, uv + px * float2(1, -1)).rgb)
		+ ToLinear(tex2D(ReShade::BackBuffer, uv + px * float2(-1, 1)).rgb)
		+ ToLinear(tex2D(ReShade::BackBuffer, uv + px * float2(1, 1)).rgb);
	c *= 0.25;
	return float4(c, LogLuma(c));
}

static const float Weight[5] = { 0.1964825502, 0.1748746219, 0.1230849775, 0.0684974676, 0.0301420000 };

float4 Blur(sampler s, float2 uv, float2 stride)
{
	float4 sum = tex2D(s, uv) * Weight[0];
	float total = Weight[0];
	for (int i = 1; i < 5; i++)
	{
		sum += (tex2D(s, uv + stride * i) + tex2D(s, uv - stride * i)) * Weight[i];
		total += Weight[i] * 2.0;
	}
	return sum / total;
}

float4 PS_WideDown(float4 pos : SV_Position, float2 uv : TEXCOORD) : SV_Target
{
	return Blur(BumEighth, uv, float2(BUFFER_RCP_WIDTH * 16.0, 0.0));
}
float4 PS_WideV(float4 pos : SV_Position, float2 uv : TEXCOORD) : SV_Target
{
	return Blur(BumWideA, uv, float2(0.0, BUFFER_RCP_HEIGHT * 40.0));
}
float4 PS_WideH(float4 pos : SV_Position, float2 uv : TEXCOORD) : SV_Target
{
	return Blur(BumWideB, uv, float2(BUFFER_RCP_WIDTH * 40.0, 0.0));
}
float4 PS_Glow(float4 pos : SV_Position, float2 uv : TEXCOORD) : SV_Target
{
	float4 sum = 0.0;
	float total = 0.0;
	for (int y = -2; y <= 2; y++)
		for (int x = -2; x <= 2; x++)
		{
			float w = exp(-0.3 * (x * x + y * y));
			float3 c = tex2D(BumEighth, uv + float2(x, y) * BUFFER_PIXEL_SIZE * 12.0).rgb;
			sum.rgb += c * smoothstep(0.55, 1.0, max(c.r, max(c.g, c.b))) * w;
			total += w;
		}
	return sum / total;
}

float PS_Scene(float4 pos : SV_Position, float2 uv : TEXCOORD) : SV_Target { return tex2D(BumWideA, uv).a; }

float4 PS_Final(float4 pos : SV_Position, float2 uv : TEXCOORD) : SV_Target
{
	float3 c = ToLinear(tex2D(ReShade::BackBuffer, uv).rgb);
	float here = LogLuma(c);
	float4 wide = tex2D(BumWideA, uv);
	float around = wide.a;

	// Light. Both masks mix the pixel with its surroundings, so an edge gets no halo.
	float judged = lerp(here, around, 0.5);
	// a clear blue sky is light itself: the calming and the film look leave it alone
	float3 tint = lerp(saturate(c), wide.rgb, 0.5);
	float clear = smoothstep(0.10, 0.40, (tint.b - tint.r) / max(tint.b, 1e-4)) * smoothstep(-4.0, -2.0, judged);
	float ev = Exposure + PlusLight * 0.7;
	ev += Shadows * 0.9 * smoothstep(-2.6, -6.5, judged) * smoothstep(-9.9, -7.5, here);
	ev -= Highlights * 1.0 * smoothstep(-1.8, -0.1, lerp(here, around, 0.12)) * (1.0 - 0.7 * smoothstep(-0.25, 0.0, here)) * (1.0 - clear); // white stays near white
	// more difference between a thing and its surroundings, in the middle tones alone
	float middle = smoothstep(-8.5, -5.0, here) * (1.0 - smoothstep(-3.2, -1.5, here)); // never the sky: it would glow around every branch
	ev += clamp((here - around) * Depth * 0.45, -0.22, 0.30) * middle;
	c *= exp2(ev);

	c += tex2D(BumGlow, uv).rgb * float3(1.0, 0.95, 0.88) * Glow * 0.30 * (1.0 - saturate(c));

	// Colour
	float3 lab = ToOklab(c);
	float chroma = length(lab.yz);
	float hue = degrees(atan2(lab.z, lab.y));
	hue = hue < 0.0 ? hue + 360.0 : hue;
	float sure = smoothstep(0.015, 0.05, chroma); // greys have no hue to speak of
	float skin = HueMask(hue, 55.0, 35.0) * sure;
	float green = HueMask(hue, 125.0, 35.0) * sure;
	float blue = HueMask(hue, 245.0, 50.0) * sure;

	float gain = 1.0 + Vibrance * 0.8 * (1.0 - smoothstep(0.02, 0.22, chroma)) * (1.0 - 0.65 * skin) * lerp(0.15, 1.0, sure); // white clouds stay white
	gain += Sky * 0.35 * blue * (1.0 - smoothstep(0.08, 0.22, chroma));
	gain -= Foliage * 0.20 * green * smoothstep(0.10, 0.22, chroma); // calms neon grass
	float turn = radians(Foliage * 12.0 * green); // yellow green towards leaf green
	turn -= radians(clamp(hue - 104.0, 0.0, 45.0)) * Earth * HueMask(hue, 135.0, 45.0) * sure; // olive leaves
	float2 ab = float2(lab.y * cos(turn) - lab.z * sin(turn), lab.y * sin(turn) + lab.z * cos(turn)) * gain;
	ab *= (1.0 + Saturation * (1.0 - clear)) * (1.0 + PlusColour * 0.7);
	// film: greens get duller and darker, the way a camera sees a forest under clouds
	ab *= 1.0 - Earth * 0.45 * green;
	lab.x *= 1.0 - Earth * 0.14 * green;
	ab += float2(0.004, 0.018) * (Warmth + PlusWarmth) * lab.x;
	// film: shade and middle tones lean to earth, not to blue green; whites stay white, black stays black
	float day = smoothstep(-5.6, -2.2, tex2Dlod(BumScene, float4(0.5, 0.5, 0.0, 6.0)).r);
	float earth = smoothstep(0.03, 0.18, lab.x) * (1.0 - smoothstep(0.40, 0.80, lab.x));
	ab += float2(0.0105, 0.0155) * earth * Toning * day * (1.0 - clear) * (1.0 - smoothstep(0.05, 0.14, chroma));
	// film: deeper middle tones; black and white stay where they are
	// and less of it the darker the whole scene is, so a night is not buried
	float deep = pow(saturate(lab.x), 1.0 + Film * day * (1.0 - 0.75 * clear));
	ab *= lerp(1.0, deep / max(lab.x, 1e-4), 0.7);
	lab.x = lab.x > 1.0 ? lab.x : deep;
	// the player's contrast: an S that leaves black, middle grey and white alone
	float within = saturate(lab.x);
	lab.x += PlusContrast * 1.6 * within * (1.0 - within) * (within - 0.5);
	c = FromOklab(float3(lab.x, ab));

	// Out of range colours lose colour, not their shape; then a soft shoulder instead of a clip.
	float grey = saturate(Luma(c));
	float low = min(c.r, min(c.g, c.b));
	if (low < 0.0)
		c = lerp(grey.xxx, c, saturate(grey / max(grey - low, 1e-5)));
	float high = max(c.r, max(c.g, c.b));
	if (high > 0.9)
		c *= (0.9 + 0.1 * tanh((high - 0.9) * 15.0)) / high;

	c = ToDisplay(saturate(c));
	// triangular noise of one 8 bit step, none at pure black
	float n1 = frac(52.9829189 * frac(dot(pos.xy, float2(0.06711056, 0.00583715))));
	float n2 = frac(52.9829189 * frac(dot(pos.xy + 47.0, float2(0.06711056, 0.00583715))));
	c += (n1 - n2) / 255.0 * smoothstep(0.0, 0.02, max(c.r, max(c.g, c.b)));
	return float4(c, 1.0);
}

technique BumReal < ui_label = "Bum - Hinh anh chan that"; ui_tooltip = "Mau sac va anh sang tu nhien, phat trien boi Bum."; >
{
	pass { VertexShader = PostProcessVS; PixelShader = PS_Eighth; RenderTarget = BumEighthTex; }
	pass { VertexShader = PostProcessVS; PixelShader = PS_Glow; RenderTarget = BumGlowTex; }
	pass { VertexShader = PostProcessVS; PixelShader = PS_WideDown; RenderTarget = BumWideATex; }
	pass { VertexShader = PostProcessVS; PixelShader = PS_WideV; RenderTarget = BumWideBTex; }
	pass { VertexShader = PostProcessVS; PixelShader = PS_WideH; RenderTarget = BumWideATex; }
	pass { VertexShader = PostProcessVS; PixelShader = PS_Scene; RenderTarget = BumSceneTex; }
	pass { VertexShader = PostProcessVS; PixelShader = PS_Final; }
}
