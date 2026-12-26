/*
** Command & Conquer Renegade(tm)
** Copyright 2026 OpenW3D Contributors.
**
** This program is free software: you can redistribute it and/or modify
** it under the terms of the GNU General Public License as published by
** the Free Software Foundation, either version 3 of the License, or
** (at your option) any later version.
**
** This program is distributed in the hope that it will be useful,
** but WITHOUT ANY WARRANTY; without even the implied warranty of
** MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
** GNU General Public License for more details.
**
** You should have received a copy of the GNU General Public License
** along with this program.  If not, see <http://www.gnu.org/licenses/>.
*/

/*
** WebGPU backend: shaders of the world picture's effects (wg_scene.cpp). HDR and bloom are the ones of the Vulkan
** backend (../vulkan/shaders/hdr_*.comp) as full-screen passes.
*/

#pragma once

namespace wgrhi {

// What Device::Filter hands to each of them.
#define FILTER_HEADER R"wgsl(
struct Filter {
	size : vec4f,			// 1 / target size, 1 / size of the first image
	params : vec4f,
}
@group(0) @binding(0) var<uniform> f : Filter;
@group(1) @binding(0) var image0 : texture_2d<f32>;
@group(1) @binding(1) var image1 : texture_2d<f32>;
@group(1) @binding(2) var linear_clamp : sampler;

@vertex fn vertex_main(@builtin(vertex_index) i : u32) -> @builtin(position) vec4f {
	return vec4f(f32((i << 1u) & 2u) * 2.0 - 1.0, 1.0 - f32(i & 2u) * 2.0, 0.0, 1.0);
}
)wgsl"

// Bloom: one step down to half the size with a 13-tap filter (four overlapping 2x2 boxes around the centre box, as in
// the Call of Duty: Advanced Warfare bloom). The first step takes only the light above the threshold, and weights each
// box by 1 / (1 + luma) so that single bright pixels don't flicker.
// params: x = first step, y = threshold, z = knee
static const char BloomDownShader[] = FILTER_HEADER R"wgsl(
fn luma(c : vec3f) -> f32 { return dot(c, vec3f(0.2126, 0.7152, 0.0722)); }

fn bright(c : vec3f) -> vec3f {
	let m = max(c.r, max(c.g, c.b));
	let knee = max(f.params.z, 1e-4);
	var soft = clamp(m - f.params.y + knee, 0.0, 2.0 * knee);
	soft = soft * soft / (4.0 * knee);
	return c * (max(soft, m - f.params.y) / max(m, 1e-4));
}

fn tap(uv : vec2f, x : f32, y : f32) -> vec3f {
	return clamp(textureSampleLevel(image0, linear_clamp, uv + f.size.zw * vec2f(x, y), 0.0).rgb, vec3f(0.0), vec3f(1000.0));
}

@fragment fn fragment_main(@builtin(position) position : vec4f) -> @location(0) vec4f {
	let uv = position.xy * f.size.xy;
	let a = tap(uv, -2.0, -2.0); let b = tap(uv, 0.0, -2.0); let c = tap(uv, 2.0, -2.0);
	let d = tap(uv, -1.0, -1.0); let e = tap(uv, 1.0, -1.0);
	let h = tap(uv, -2.0, 0.0); let g = tap(uv, 0.0, 0.0); let i = tap(uv, 2.0, 0.0);
	let j = tap(uv, -1.0, 1.0); let k = tap(uv, 1.0, 1.0);
	let l = tap(uv, -2.0, 2.0); let m = tap(uv, 0.0, 2.0); let n = tap(uv, 2.0, 2.0);
	if (f.params.x < 0.5) {
		return vec4f((d + e + j + k) * 0.125 + (a + c + l + n) * 0.03125 + (b + h + i + m) * 0.0625 + g * 0.125, 1.0);
	}
	let b0 = bright((d + e + j + k) * 0.25);
	let b1 = bright((a + b + h + g) * 0.25);
	let b2 = bright((b + c + g + i) * 0.25);
	let b3 = bright((h + g + l + m) * 0.25);
	let b4 = bright((g + i + m + n) * 0.25);
	let w0 = 0.5 / (1.0 + luma(b0));
	let w1 = 0.125 / (1.0 + luma(b1));
	let w2 = 0.125 / (1.0 + luma(b2));
	let w3 = 0.125 / (1.0 + luma(b3));
	let w4 = 0.125 / (1.0 + luma(b4));
	return vec4f((b0 * w0 + b1 * w1 + b2 * w2 + b3 * w3 + b4 * w4) / (w0 + w1 + w2 + w3 + w4), 1.0);
}
)wgsl";

// Bloom: one step up again. The next smaller level (image0), widened with a 3x3 tent filter, plus this one (image1).
// params: x = radius
static const char BloomUpShader[] = FILTER_HEADER R"wgsl(
fn tap(uv : vec2f, x : f32, y : f32) -> vec3f {
	return textureSampleLevel(image0, linear_clamp, uv + f.size.zw * f.params.x * vec2f(x, y), 0.0).rgb;
}

@fragment fn fragment_main(@builtin(position) position : vec4f) -> @location(0) vec4f {
	let uv = position.xy * f.size.xy;
	let sum = tap(uv, -1.0, -1.0) + tap(uv, 1.0, -1.0) + tap(uv, -1.0, 1.0) + tap(uv, 1.0, 1.0) +
		2.0 * (tap(uv, 0.0, -1.0) + tap(uv, 0.0, 1.0) + tap(uv, -1.0, 0.0) + tap(uv, 1.0, 0.0)) + 4.0 * tap(uv, 0.0, 0.0);
	return vec4f(textureLoad(image1, vec2i(position.xy), 0).rgb + sum / 16.0, 1.0);
}
)wgsl";

// Tone mapping: colours below the shoulder stay as they are, brighter ones approach white. The brightest channel
// decides, so that the hue stays; very bright colours turn white like on an overexposed film.
// params: x = bloom strength, y = shoulder, z = exposure, w = how fast colours turn white
static const char ToneMapShader[] = FILTER_HEADER R"wgsl(
@fragment fn fragment_main(@builtin(position) position : vec4f) -> @location(0) vec4f {
	let c = textureLoad(image0, vec2i(position.xy), 0);
	let bloom = textureSampleLevel(image1, linear_clamp, position.xy * f.size.xy, 0.0).rgb;
	let light = clamp(c.rgb, vec3f(0.0), vec3f(1000.0)) * f.params.z + bloom * f.params.x;
	let m = max(light.r, max(light.g, light.b));
	let k = f.params.y;
	let curve = select(k + (1.0 - k) * (1.0 - exp(-(m - k) / (1.0 - k))), m, m <= k);
	var mapped = light * (curve / max(m, 1e-5));
	let excess = clamp((m - 1.0) * f.params.w, 0.0, 1.0);
	mapped = mix(mapped, vec3f(max(mapped.r, max(mapped.g, mapped.b))), excess * 0.6);
	// White stays white: light that was blended up to 1 in every channel gets no tint from what is behind it.
	mapped = mix(mapped, vec3f(max(mapped.r, max(mapped.g, mapped.b))), smoothstep(0.8, 1.0, min(light.r, min(light.g, light.b))));
	return vec4f(clamp(mapped, vec3f(0.0), vec3f(1.0)), c.a);
}
)wgsl";

} // namespace wgrhi
