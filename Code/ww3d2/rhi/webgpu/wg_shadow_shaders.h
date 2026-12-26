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

#pragma once

/*
** WebGPU backend: shaders of the shadow maps and the darkening of corners (wg_shadows.cpp).
**
** What a surface loses in shadow follows the same rules as in the Vulkan backend's ray traced version
** (../vulkan/shaders/rt_lighting.comp).
*/

namespace wgrhi {

// Depth as seen from the sun. One instance per caster, picked with the draw's first instance.
static const char ShadowMapShader[] = R"wgsl(
struct Caster { world : mat4x4f, alpha : vec4f }		// alpha: compare function, reference (0..255)
struct Cascade { from_world : mat4x4f }
@group(0) @binding(0) var<storage, read> casters : array<Caster>;
@group(0) @binding(1) var<uniform> cascade : Cascade;
@group(1) @binding(0) var image : texture_2d<f32>;
@group(1) @binding(2) var samp : sampler;

struct Out {
	@builtin(position) position : vec4f,
	@location(0) uv : vec2f,
	@location(1) @interpolate(flat) alpha : vec2f,
}

fn place(i : u32, position : vec3f) -> vec4f {
	let p = cascade.from_world * (casters[i].world * vec4f(position, 1.0));
	return vec4f(p.xy, max(p.z, 0.0), 1.0);		// what is nearer to the sun than the map reaches still casts
}

@vertex fn vertex_solid(@builtin(instance_index) i : u32, @location(0) position : vec3f) -> @builtin(position) vec4f {
	return place(i, position);
}

@vertex fn vertex_alpha(@builtin(instance_index) i : u32, @location(0) position : vec3f, @location(1) uv : vec2f) -> Out {
	return Out(place(i, position), uv, casters[i].alpha.xy);
}

@fragment fn fragment_alpha(in : Out) {
	let a = floor(textureSample(image, samp, in.uv).a * 255.0 + 0.5);
	var pass_ = true;
	switch (i32(in.alpha.x)) {			// D3DCMP_*
		case 1: { pass_ = false; }
		case 2: { pass_ = a < in.alpha.y; }
		case 3: { pass_ = a == in.alpha.y; }
		case 4: { pass_ = a <= in.alpha.y; }
		case 5: { pass_ = a > in.alpha.y; }
		case 6: { pass_ = a != in.alpha.y; }
		case 7: { pass_ = a >= in.alpha.y; }
		default: {}
	}
	if (!pass_) { discard; }
}
)wgsl";

// Goes in front of the ones below: the world picture's depth and marks have one or several samples per pixel. The
// last argument of textureLoad is the level or the sample, both 0 for the first.
static const char OneSampleHeader[] = R"wgsl(
alias DepthImage = texture_depth_2d;
alias MarksImage = texture_2d<f32>;
const SAMPLES = 1;
)wgsl";
static const char MultiSampleHeader[] = R"wgsl(
alias DepthImage = texture_depth_multisampled_2d;
alias MarksImage = texture_multisampled_2d<f32>;
const SAMPLES = 4;
)wgsl";

#define SHADING_HEADER R"wgsl(
struct Shading {				// must match ShadingConstants in wg_shadows.cpp
	camera_to_world : mat4x4f,
	cascades : array<mat4x4f, 3>,
	sun : vec4f,				// towards the sun; w = shadows on
	projection : vec4f,			// _11, _22, _34 (the way the camera looks along z), _43
	size : vec4f,				// width, height, |_33|, AO strength
	texels : vec4f,				// metres per texel of the cascades; w = metres of depth they cover
	params : vec4f,				// AO radius (m), distance where the shadows end
}
@group(0) @binding(0) var<uniform> s : Shading;
@group(0) @binding(1) var depth_image : DepthImage;
@group(0) @binding(2) var marks_image : MarksImage;
@group(0) @binding(3) var ao_image : texture_2d<f32>;
@group(0) @binding(4) var shadow_maps : texture_depth_2d_array;		// per cascade: level geometry, everything else
@group(0) @binding(5) var shadow_sampler : sampler_comparison;

@vertex fn vertex_main(@builtin(vertex_index) i : u32) -> @builtin(position) vec4f {
	return vec4f(f32((i << 1u) & 2u) * 2.0 - 1.0, 1.0 - f32(i & 2u) * 2.0, 0.0, 1.0);
}

// Distance along the view direction.
fn view_distance(depth : f32) -> f32 {
	return s.projection.w / min(depth - s.size.z, -1e-7);
}

// Camera space, but z = distance in front of the camera. (D3D9 samples at the pixels' corners: no + 0.5.)
fn camera_at(p : vec2i, sample : i32) -> vec3f {
	let d = view_distance(textureLoad(depth_image, p, sample));
	let ndc = vec2f(2.0 * f32(p.x) / s.size.x - 1.0, 1.0 - 2.0 * f32(p.y) / s.size.y);
	return vec3f(ndc * d / s.projection.xy, d);
}

// To the neighbour on the side that continues the surface.
fn neighbour(p : vec2i, step : vec2i, centre : vec3f, sample : i32) -> vec3f {
	let last = vec2i(s.size.xy) - 1;
	let a = camera_at(clamp(p + step, vec2i(0), last), sample) - centre;
	let b = centre - camera_at(clamp(p - step, vec2i(0), last), sample);
	return select(b, a, abs(a.z) <= abs(b.z));
}

fn normal_at(p : vec2i, centre : vec3f, sample : i32) -> vec3f {
	let n = cross(neighbour(p, vec2i(1, 0), centre, sample), neighbour(p, vec2i(0, 1), centre, sample));
	let l = length(n);
	let unit = select(-normalize(centre), n / max(l, 1e-20), l > 1e-12);
	return select(unit, -unit, dot(unit, centre) > 0.0);
}

// Blades of grass and leaves (wg_plant_shaders.h) are too fine to have a direction of their own.
fn is_grass(kind : f32) -> bool { return kind > 0.1 && kind < 0.4; }
fn is_leaf(kind : f32) -> bool { return kind > 0.7 && kind < 0.8; }
)wgsl"

static const char ShadingHeader[] = SHADING_HEADER;		// for wg_weather.cpp

// Ambient occlusion at half the size: how much of the surroundings within the radius is solid. The points tried lie
// along cosine-weighted directions at evenly spread distances, which gives the same mean as rays that count
// 1 - distance / radius for what they hit. Writes the open part and the distance (for the filter after it).
static const char OcclusionShader[] = SHADING_HEADER R"wgsl(
const COUNT = 16;

@fragment fn fragment_main(@builtin(position) position : vec4f) -> @location(0) vec4f {
	let p = min(vec2i(position.xy) * 2, vec2i(s.size.xy) - 1);
	if (textureLoad(marks_image, p, 0).b < 0.4) {		// sky, grass
		return vec4f(1.0, 60000.0, 0.0, 1.0);
	}
	let centre = camera_at(p, 0);
	let n = normal_at(p, centre, 0);
	let t = normalize(select(cross(n, vec3f(1.0, 0.0, 0.0)), cross(n, vec3f(0.0, 0.0, 1.0)), abs(n.z) < 0.9));
	let b = cross(n, t);
	let radius = min(s.params.x, 0.3 + 0.5 * centre.z);		// close by, it would cover the whole picture
	let origin = centre + n * (0.02 + centre.z * 0.003);
	// 16 different patterns, one for each pixel of a 4x4 block; the filter averages over the block.
	let cell = vec2i(position.xy) & vec2i(3);
	let order = array<i32, 16>(0, 8, 2, 10, 12, 4, 14, 6, 3, 11, 1, 9, 15, 7, 13, 5);
	let turn = f32(order[cell.y * 4 + cell.x]) / 16.0;
	var solid = 0.0;
	for (var i = 0; i < COUNT; i++) {
		let u = (f32(i) + turn) / f32(COUNT);
		let angle = 6.2831853 * fract(f32(i) * 0.61803399 + turn);
		let away = radius * fract(f32(i) * 0.75487767 + turn * 0.56984029 + 0.03);
		let direction = (t * cos(angle) + b * sin(angle)) * sqrt(u) + n * sqrt(1.0 - u);
		let q = origin + direction * away;
		if (q.z < 0.05) {
			continue;
		}
		let ndc = q.xy * s.projection.xy / q.z;
		let pixel = vec2i(floor(vec2f(ndc.x + 1.0, 1.0 - ndc.y) * 0.5 * s.size.xy + 0.5));
		if (any(pixel < vec2i(0)) || any(pixel >= vec2i(s.size.xy))) {
			continue;
		}
		let behind = q.z - view_distance(textureLoad(depth_image, pixel, 0));
		if (behind > 0.01 && behind < radius) {
			solid += 1.0;
		}
	}
	return vec4f(1.0 - solid / f32(COUNT), centre.z, 0.0, 1.0);
}
)wgsl";

// Smooths the occlusion (4 pixels wide, matching its pattern) without crossing the edges of objects.
#define OCCLUSION_BLUR(STEP) SHADING_HEADER R"wgsl(
@fragment fn fragment_main(@builtin(position) position : vec4f) -> @location(0) vec4f {
	let p = vec2i(position.xy);
	let last = vec2i(textureDimensions(ao_image)) - 1;
	let centre = textureLoad(ao_image, p, 0);
	var sum = centre.r;
	var weight = 1.0;
	for (var i = -3; i <= 3; i++) {
		if (i == 0) { continue; }
		let v = textureLoad(ao_image, clamp(p + )wgsl" STEP R"wgsl( * i, vec2i(0), last), 0);
		let w = (1.0 - abs(f32(i)) * 0.2) * max(0.0, 1.0 - abs(v.g - centre.g) / (0.05 + centre.g * 0.03));
		sum += v.r * w;
		weight += w;
	}
	return vec4f(sum / weight, centre.g, 0.0, 1.0);
}
)wgsl"
static const char OcclusionBlurXShader[] = OCCLUSION_BLUR("vec2i(1, 0)");
static const char OcclusionBlurYShader[] = OCCLUSION_BLUR("vec2i(0, 1)");

// What is left of the picture's light, multiplied onto it. Marks (wg_shaders.h): r = the part of the colour the sun
// gave, g = how much the occlusion counts, b = kind of surface: 0 left alone, 0.5 prelit, 1 lit at run time,
// 0.25 grass, 0.75 leaves.
// The prelit level has the shadows of the level itself in its colours already. There only other things cast, and only
// where the level doesn't shade the place anyway.
static const char ApplyShader[] = SHADING_HEADER R"wgsl(
// Part of the light that is blocked: a 5x5 texel tent from nine bilinear comparisons.
fn blocked(uv : vec2f, depth : f32, layer : i32) -> f32 {
	let size = f32(textureDimensions(shadow_maps).x);
	let at = uv * size;
	let base = floor(at + 0.5);
	let f = at + 0.5 - base;
	let w0 = 4.0 - 3.0 * f; let w1 = vec2f(7.0); let w2 = 1.0 + 3.0 * f;
	let o0 = (3.0 - 2.0 * f) / w0 - 2.0; let o1 = (3.0 + f) / w1; let o2 = f / w2 + 2.0;
	let c = (base - 0.5) / size;
	let e = 1.0 / size;
	var sum = 0.0;
	let wx = array<f32, 3>(w0.x, w1.x, w2.x); let wy = array<f32, 3>(w0.y, w1.y, w2.y);
	let ox = array<f32, 3>(o0.x, o1.x, o2.x); let oy = array<f32, 3>(o0.y, o1.y, o2.y);
	for (var y = 0; y < 3; y++) {
		for (var x = 0; x < 3; x++) {
			sum += wx[x] * wy[y] * textureSampleCompareLevel(shadow_maps, shadow_sampler, c + vec2f(ox[x], oy[y]) * e, layer, depth);
		}
	}
	return 1.0 - sum / 144.0;
}

fn in_cascade(world : vec3f, normal : vec3f, slope : f32, cascade : i32, dynamic : bool) -> f32 {
	let texel = s.texels[cascade];
	let p = (s.cascades[cascade] * vec4f(world + normal * (0.015 + texel * 2.0 * slope), 1.0)).xyz;
	let uv = vec2f(p.x * 0.5 + 0.5, 0.5 - p.y * 0.5);
	let depth = p.z - (0.01 + texel * 0.75) / s.texels.w;
	let others = blocked(uv, depth, cascade * 2 + 1);
	if (dynamic) {
		return max(others, blocked(uv, depth, cascade * 2));
	}
	if (others == 0.0) {
		return 0.0;
	}
	return others * (1.0 - blocked(uv, depth - 0.05 / s.texels.w, cascade * 2));
}

fn sun_shadow(world : vec3f, normal : vec3f, distance : f32, dynamic : bool) -> f32 {
	let facing = dot(normal, s.sun.xyz);
	if (facing <= 0.0 || distance >= s.params.y) {
		return 0.0;
	}
	let slope = clamp(sqrt(1.0 - facing * facing) / max(facing, 0.1), 0.3, 2.0);
	for (var i = 0; i < 3; i++) {
		let p = s.cascades[i] * vec4f(world, 1.0);
		let edge = max(abs(p.x), abs(p.y));
		if (edge < 0.98) {
			var shadow = in_cascade(world, normal, slope, i, dynamic);
			let next = smoothstep(0.88, 0.98, edge);
			if (next > 0.0 && i < 2) {		// no visible line where the coarser map begins
				shadow = mix(shadow, in_cascade(world, normal, slope, i + 1, dynamic), next);
			}
			// Prelit: how much the sun gives isn't known, but nothing where it only grazes the surface.
			return shadow * select(smoothstep(0.0, 0.25, facing), 1.0, dynamic) * (1.0 - smoothstep(0.8, 1.0, distance / s.params.y));
		}
	}
	return 0.0;
}

// The four nearest pixels of the half-size occlusion, those of this surface only.
fn occlusion(p : vec2i, distance : f32) -> f32 {
	let at = vec2f(p) * 0.5;
	let base = vec2i(floor(at));
	let f = at - floor(at);
	let last = vec2i(textureDimensions(ao_image)) - 1;
	var sum = 0.0;
	var weight = 0.0;
	for (var i = 0; i < 4; i++) {
		let o = vec2i(i & 1, i >> 1u);
		let v = textureLoad(ao_image, clamp(base + o, vec2i(0), last), 0);
		let w = mix(1.0 - f.x, f.x, f32(o.x)) * mix(1.0 - f.y, f.y, f32(o.y)) * max(0.0, 1.0 - abs(v.g - distance) / (0.1 + distance * 0.05)) + 1e-5;
		sum += w * v.r;
		weight += w;
	}
	return sum / weight;
}

fn remaining(p : vec2i, sample : i32) -> vec4f {
	let marks = textureLoad(marks_image, p, sample);
	if (marks.b == 0.0) {
		return vec4f(1.0);
	}
	let at = camera_at(p, sample);
	var light = 1.0;
	let plant = is_grass(marks.b) || is_leaf(marks.b);
	if (s.size.w > 0.0 && marks.g > 0.0 && !plant) {
		light = 1.0 - s.size.w * marks.g * (1.0 - occlusion(p, at.z));
	}
	if (s.sun.w > 0.0 && marks.r > 0.0) {
		let n = normal_at(p, at, sample);
		let flip = vec3f(1.0, 1.0, s.projection.z);
		let world = (s.camera_to_world * vec4f(at * flip, 1.0)).xyz;
		var normal = (s.camera_to_world * vec4f(n * flip, 0.0)).xyz;
		if (is_grass(marks.b)) { normal = vec3f(0.0, 0.0, 1.0); }		// like the ground below
		if (is_leaf(marks.b)) { normal = s.sun.xyz; }
		light *= 1.0 - marks.r * sun_shadow(world, normal, at.z, marks.b > 0.7);
	}
	return vec4f(vec3f(light), 1.0);
}

// Pixels whose samples belong to different surfaces are done sample by sample.
fn mixed_pixel(p : vec2i) -> bool {
	if (SAMPLES == 1) {
		return false;
	}
	let marks = textureLoad(marks_image, p, 0);
	let first = view_distance(textureLoad(depth_image, p, 0));
	for (var i = 1; i < SAMPLES; i++) {
		if (any(abs(textureLoad(marks_image, p, i) - marks) > vec4f(0.02)) ||
			abs(view_distance(textureLoad(depth_image, p, i)) - first) > 0.02 + first * 0.02) {
			return true;
		}
	}
	return false;
}

@fragment fn fragment_pixels(@builtin(position) position : vec4f) -> @location(0) vec4f {
	let p = vec2i(position.xy);
	if (mixed_pixel(p)) { discard; }
	return remaining(p, 0);
}

@fragment fn fragment_samples(@builtin(position) position : vec4f, @builtin(sample_index) sample : u32) -> @location(0) vec4f {
	let p = vec2i(position.xy);
	if (!mixed_pixel(p)) { discard; }
	return remaining(p, i32(sample));
}
)wgsl";

} // namespace wgrhi
