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
** WebGPU backend: shaders of the sky and the weather (wg_weather.cpp), after the Vulkan backend's clouds.glsl,
** sky_clouds.glsl and rt_weather.comp (../vulkan/shaders).
*/

namespace wgrhi {

#define WEATHER_BINDINGS(GROUP) R"wgsl(
struct Weather {			// WeatherConstants in wg_weather.cpp
	to_world : mat4x4f,		// from the camera
	cloud : vec4f,			// cover, gloominess, time (s), strength of the shadows
	air : vec4f,			// how far the air has moved (m), size of a shelter cell (m), ambient light (luminance)
	warm : vec4f,			// sky light towards the sun
	cold : vec4f,			// away from it
	horizon : vec4f,		// w: debug view
	sky : vec4f,
	sun : vec4f,			// towards it, w: 1 if there is one
	sun_color : vec4f,
	wet : vec4f,			// wetness, puddles, rain (0..1), time (s)
	shelter : vec4i,		// first cell x, y; 1 = valid; number of water surfaces
	water_boxes : array<vec4f, 16>,		// from x, y to x, y
	water_tops : array<vec4f, 16>,		// x: height
}
@group()wgsl" GROUP R"wgsl() @binding(0) var<uniform> weather : Weather;
@group()wgsl" GROUP R"wgsl() @binding(1) var<storage, read> shelter_heights : array<f32>;	// what rain falls on (world z), wrapping; < -1e8: not known yet
@group()wgsl" GROUP R"wgsl() @binding(2) var cloud_noise : texture_2d<f32>;
@group()wgsl" GROUP R"wgsl() @binding(3) var cloud_sampler : sampler;
)wgsl"
static const char SkyBindings[] = WEATHER_BINDINGS("2");
static const char GroundBindings[] = WEATHER_BINDINGS("1") R"wgsl(
@group(2) @binding(0) var scene_depth : texture_2d<f32>;
)wgsl";

// The cloud field shared by the sky and the shadows on the ground; Device::GetSunThroughClouds has the same function.
// Noise (512 x 512, tiling; r, g, b spread evenly over 0..1): r broad masses, g billows, b streaks of high cloud, a fine grain.
static const char CloudShader[] = R"wgsl(
const CLOUD_BASE = 420.0;			// height of the clouds' flat undersides (m, world z)
const CLOUD_THICK = 110.0;

fn cloud_at(uv : vec2f, lod : f32) -> vec4f { return textureSampleLevel(cloud_noise, cloud_sampler, uv, lod); }

fn cloud_lod(metres : f32, tile : f32) -> f32 {		// the mip level whose texels are 'metres' wide
	return max(log2(max(metres, 0.01) * 512.0 / tile), 0.0);
}

// The grain in slices 'size' m thick, blended: each slice from another part of the picture, so that the clouds are
// billows and not pillars.
fn cloud_grain(q : vec2f, z : f32, tile : f32, size : f32, footprint : f32) -> f32 {
	let at = z / size;
	let k = floor(at);
	let step_uv = vec2f(0.371, 0.713);
	let uv = q / tile + step_uv * k;
	let lod = cloud_lod(footprint, tile);
	return mix(cloud_at(uv, lod).a, cloud_at(uv + step_uv, lod).a, smoothstep(0.0, 1.0, at - k));
}

// How much cloud there could be at q (m, moving with the air), z m above the undersides: about -0.3 .. 1.3, half of it
// above 0.5. 'fine': how much of the finest grain.
fn cloud_field(q : vec2f, z : f32, time : f32, footprint : f32, fine : f32) -> f32 {
	let a = cloud_at(q / 1700.0, cloud_lod(footprint, 1700.0)).r;
	let b = cloud_at(vec2f(0.8 * q.x + 0.6 * q.y, 0.8 * q.y - 0.6 * q.x + time * 1.3) / 1070.0, cloud_lod(footprint, 1070.0)).r;
	let g = cloud_at(vec2f(0.28 * q.x - 0.96 * q.y + time * 0.9 + z * 0.3, 0.96 * q.x + 0.28 * q.y) / 610.0, cloud_lod(footprint, 610.0)).g;
	let e = cloud_grain(vec2f(0.94 * q.x + 0.34 * q.y, 0.94 * q.y - 0.34 * q.x + time * 0.8), z, 383.0, 46.0, footprint);
	var field = smoothstep(0.0, 1.0, a * 0.6 + b * 0.4) + (g - 0.5) * 0.36 + (e - 0.5) * 0.28;
	if (fine > 0.0) {
		field += (cloud_grain(vec2f(0.6 * q.x + 0.8 * q.y - time * 1.1, 0.6 * q.y - 0.8 * q.x), z, 149.0, 22.0, footprint) - 0.5) * 0.20 * fine;
	}
	return field;
}

// Above this the field is cloud.
fn cloud_threshold(cover : f32) -> f32 {
	let closed = cover * cover * cover * cover;
	return 1.15 - cover - 0.45 * closed * closed;
}

// The sun's way through the clouds: flatter than this it would stretch them endlessly.
fn cloud_slant(to_sun : vec3f) -> vec2f { return to_sun.xy / max(to_sun.z, 0.35); }
)wgsl";

// Instead of the game's two scrolling cloud pictures, on the same flat dome. Part of the module of FfpShader.
static const char SkyShader[] = R"wgsl(
@fragment fn fragment_clouds(in : VertexOut) -> @location(0) vec4f {
	let dir = normalize((weather.to_world * vec4f(in.view_position, 0.0)).xyz);
	let eye = weather.to_world[3].xyz;
	let cover = clamp(weather.cloud.x, 0.0, 1.0);
	let gloom = clamp(weather.cloud.y, 0.0, 1.0);
	let time = weather.cloud.z;
	if (dir.z <= 0.0 || cover <= 0.001) {
		return vec4f(0.0);
	}
	let moved = weather.air.xy;
	let to_sun = select(vec3f(0.3, 0.3, 0.9), weather.sun.xyz, weather.sun.w > 0.5);
	let slant = cloud_slant(to_sun);
	let threshold = cloud_threshold(cover);
	let up = sqrt(dir.z * dir.z + 0.0035);		// the layer bends down to the horizon
	let below = max(CLOUD_BASE - eye.z, 120.0);
	let along = dir.xy / up;
	let pixel = 2.0 * abs(d.misc.w) / max(abs(d.proj[1][1]), 0.01);		// radians

	let toward = dot(dir, to_sun);
	let bright = mix(weather.cold.rgb, weather.warm.rgb, clamp(toward, 0.0, 1.0)) * (1.0 - 0.05 * gloom);
	let dark = mix(bright * mix(0.74, 0.84, gloom), weather.horizon.rgb * mix(0.92, 1.05, gloom), 0.35);
	let closed = smoothstep(0.6, 1.0, cover);

	// Low clouds: a few steps through the layer, each with a look towards the sun.
	const STEPS = 9;
	let start = fract(52.9829189 * fract(dot(in.position.xy, vec2f(0.06711056, 0.00583715))));
	let stride = CLOUD_THICK / f32(STEPS);
	let path = min(1.0 / up, 4.0) * stride;
	var transmit = 1.0;
	var light = vec3f(0.0);
	for (var i = 0; i < STEPS; i++) {
		let h = (f32(i) + start) / f32(STEPS);
		let away = below + h * CLOUD_THICK;
		let q = eye.xy + along * away - moved;
		let footprint = max(away / up * pixel / up, stride * length(along) * 0.15);
		let field = cloud_field(q, h * CLOUD_THICK, time, footprint, 1.0) - threshold;
		let density = clamp((field - h * h * 0.55) / 0.26, 0.0, 1.0) * smoothstep(0.0, 0.12, h);
		if (density <= 0.0) {
			continue;
		}
		// What lies between here and the sun.
		var between = 0.0;
		var sunward = field;
		for (var k = 1; k <= 3; k++) {
			let rise = f32(k * k) * 14.0;
			let hk = h + rise / CLOUD_THICK;
			if (hk < 1.0) {
				let f = cloud_field(q + slant * rise, hk * CLOUD_THICK, time, footprint + rise * 0.35, 0.0) - threshold;
				if (k == 2) { sunward = f; }
				between += clamp((f - hk * hk * 0.55) / 0.26, 0.0, 1.0) * f32(2 * k - 1) * 14.0;
			}
		}
		var sunlit = exp(-between * 0.035) * 0.75 + exp(-between * 0.009) * 0.25;
		sunlit *= 1.0 - 0.75 * gloom * smoothstep(0.5, 1.0, cover);
		// From below, thick cloud is darker than thin cloud.
		let thin = exp(-max(field - 0.10, 0.0) * 1.7);
		var here = mix(dark * mix(mix(0.90, 0.88, gloom), 1.18, thin), bright, sunlit);
		// A closed cover is not flat: broad banks with dark bellies and lighter gaps, their billows lit from one side, and
		// a bright patch where the sun is.
		let belly = smoothstep(0.35, 1.25, field);
		let banks = mix(1.22, 0.80, belly) + clamp((field - sunward) * 0.6, -0.14, 0.14) + 0.12 * pow(max(toward, 0.0), 5.0) * (1.0 - 0.6 * belly);
		here *= mix(1.0, banks * mix(1.05, 1.16, smoothstep(0.75, 1.0, gloom)), closed);		// (as bright on average as the old pictures)
		// Thin edges before the sun glow.
		here += bright * (pow(max(toward, 0.0), 24.0) * exp(-between * 0.05) * (1.0 - gloom * 0.8) * 0.45);
		let through = exp(-density * path * 0.055);
		light += here * transmit * (1.0 - through);
		transmit *= through;
		if (transmit < 0.02) {
			break;
		}
	}
	var alpha = 1.0 - transmit;

	// High streaks above them.
	let q = eye.xy + along * 1500.0 - moved * 1.6;
	let streak = vec2f(0.94 * q.x + 0.34 * q.y, 0.94 * q.y - 0.34 * q.x);
	let lod = cloud_lod(1500.0 * pixel / (up * up), 2600.0);
	var veil = cloud_at(streak / vec2f(7900.0, 2600.0), lod).b * 0.65 + cloud_at(streak / vec2f(2900.0, 1170.0) + 0.37, lod + 1.2).b * 0.35;
	veil = smoothstep(0.52, 1.0, veil) * 0.42 * smoothstep(0.0, 0.15, cover);
	veil = max(veil, 0.8 * gloom * smoothstep(0.4, 0.9, cover));		// an even grey behind the gaps
	light += mix(bright, weather.horizon.rgb, 0.25) * veil * transmit;
	alpha += veil * transmit;

	// Into the haze at the horizon.
	var color = select(bright, light / max(alpha, 1e-4), alpha > 1e-4);
	color = mix(weather.horizon.rgb, color, smoothstep(0.02, 0.30, dir.z) * 0.75 + 0.25 * smoothstep(0.0, 0.10, dir.z));
	alpha *= smoothstep(0.012, 0.13, dir.z);
	color += (start - 0.5) / 255.0;		// no bands
	return vec4f(max(color, vec3f(0.0)), clamp(alpha, 0.0, 1.0));
}
)wgsl";

// Over the opaque world: result = rgb + what is there * a. After a sample header, ShadingHeader, GroundBindings,
// SceneBehindShader and CloudShader.
static const char GroundShader[] = R"wgsl(
const SHELTER_SIZE = 128;

fn luma(c : vec3f) -> f32 { return dot(c, vec3f(0.299, 0.587, 0.114)); }

fn hash2(p : vec2f) -> vec2f {
	var q = fract(p.xyx * vec3f(0.1031, 0.1030, 0.0973));
	q += dot(q, q.yzx + 33.33);
	return fract((q.xx + q.yz) * q.zy);
}

// 1 under the open sky, 0 under a roof.
fn open_sky(world : vec3f, moving : bool) -> f32 {
	if (weather.shelter.z == 0) {
		return 1.0;
	}
	let at = world.xy / weather.air.z - 0.5;
	let base = vec2i(floor(at));
	let first = base - weather.shelter.xy;
	if (any(first < vec2i(0)) || any(first >= vec2i(SHELTER_SIZE - 1))) {
		return 1.0;			// too far away to know
	}
	let f = at - floor(at);
	var sum = 0.0;
	for (var k = 0; k < 4; k++) {
		let o = vec2i(k & 1, k >> 1u);
		let c = (base + o) & vec2i(SHELTER_SIZE - 1);
		let top = shelter_heights[c.y * SHELTER_SIZE + c.x];
		if (top < -1e8) {
			return 0.0;		// not looked at yet
		}
		// (a place well below this one is not what the rain hits here: the other side of a wall)
		let below = select(smoothstep(-1.7, -1.1, top - world.z), 1.0, moving);
		sum += below * (1.0 - smoothstep(0.9, 1.5, top - world.z)) * select(1.0 - f.x, f.x, o.x != 0) * select(1.0 - f.y, f.y, o.y != 0);
	}
	return smoothstep(0.45, 1.0, sum);
}

fn under_water(world : vec3f) -> bool {
	for (var i = 0; i < weather.shelter.w; i++) {
		let box = weather.water_boxes[i];
		if (world.z < weather.water_tops[i].x - 0.02 && all(world.xy > box.xy) && all(world.xy < box.zw)) {
			return true;
		}
	}
	return false;
}

// Slope of the rings that drops make: each cell of a grid gets one drop now and then, somewhere else each time.
fn rings(x : vec2f, cell : f32, time : f32, amount : f32) -> vec2f {
	let at = x / cell;
	let c = floor(at);
	var slope = vec2f(0.0);
	for (var i = 0; i < 4; i++) {
		let n = c + vec2f(f32(i & 1), f32(i >> 1u)) * (step(vec2f(0.5), fract(at)) * 2.0 - 1.0);
		let turn = time * (0.9 + 0.5 * hash2(n + 7.3).x) + hash2(n).y;
		let age = fract(turn);
		let r = hash2(n + floor(turn) * 17.31);
		if (r.x * 0.999 > amount) {
			continue;
		}
		let to = at - (n + 0.25 + 0.5 * fract(r * 7.77));
		let ring = (length(to) * cell - age * 0.30) / 0.022;
		slope += to / max(length(to), 1e-3) * sin(clamp(ring, -3.1416, 3.1416)) * (1.0 - age) * (1.0 - age);
	}
	return slope;
}

fn ground(p : vec2i, sample : i32) -> vec4f {
	const NOTHING = vec4f(0.0, 0.0, 0.0, 1.0);
	let marks = textureLoad(marks_image, p, sample);
	let clear = marks.g;			// fog in front
	if (marks.b == 0.0 || clear <= 0.01) {
		return NOTHING;
	}
	let moving = marks.b > 0.7;
	let at = camera_at(p, sample);
	let flip = vec3f(1.0, 1.0, s.projection.z);
	let world = (s.camera_to_world * vec4f(at * flip, 1.0)).xyz;
	var normal = (s.camera_to_world * vec4f(normal_at(p, at, sample) * flip, 0.0)).xyz;
	if (is_grass(marks.b) || is_leaf(marks.b)) { normal = vec3f(0.0, 0.0, 1.0); }
	let to_surface = world - s.camera_to_world[3].xyz;
	let distance = length(to_surface);
	let view_dir = to_surface / max(distance, 1e-4);
	// (a wall belongs to the open place before it, not to the roof on top of it)
	let open = open_sky(world + vec3f(normal.xy * 0.9, 0.0), moving || normal.z < 0.5);
	if (open <= 0.0) {
		return NOTHING;
	}

	// Clouds before the sun.
	var lost = 0.0;
	let facing = dot(normal, weather.sun.xyz);
	if (weather.cloud.w > 0.0 && facing > 0.0) {
		let q = world.xy + cloud_slant(weather.sun.xyz) * max(CLOUD_BASE - world.z, 0.0) - weather.air.xy;
		let shade = smoothstep(-0.08, 0.24, cloud_field(q, 0.0, weather.cloud.z, 32.0, 0.0) - cloud_threshold(weather.cloud.x));		// soft: the sun is not a point
		let sun = luma(weather.sun_color.rgb) * smoothstep(0.0, 0.5, facing);
		lost = weather.cloud.w * shade * open * select(sun / (sun + weather.air.w + 0.05), marks.r / clear, moving);
	}
	let wetness = weather.wet.x;
	if (wetness <= 0.002 || normal.z <= 0.25 || marks.a < 0.5 || under_water(world)) {
		if (weather.horizon.w > 0.5) { return vec4f(lost, 0.0, 0.0, 0.0); }
		return vec4f(0.0, 0.0, 0.0, 1.0 - lost * clear);
	}

	// Rain: upward faces get darker and glossier, flat ones collect puddles.
	let before = textureLoad(scene_behind, p, 0).rgb;
	var color = before * (1.0 - lost);
	let lum = luma(color);
	let damp = wetness * open * smoothstep(0.25, 0.8, normal.z) * select(1.0, 0.45, moving);
	var pool = 0.0;
	var rim = 0.0;
	let level = weather.wet.y;
	if (!moving && level > 0.0 && normal.z > 0.965) {
		let x = world.xy + (vec2f(water_noise(world.xy * 1.3 + 7.0), water_noise(world.xy * 1.3 + 43.0)) - 0.5) * 0.5;
		let hollow = water_noise(x * 0.34) * 0.72 + water_noise(x * 0.86 + 31.7) * 0.28;
		let edge = 0.77 - 0.20 * level;
		let lies = smoothstep(0.965, 0.985, normal.z) * open * smoothstep(0.0, 0.2, level) * (1.0 - smoothstep(30.0, 45.0, distance));
		pool = smoothstep(edge, edge + 0.035, hollow) * lies;
		rim = smoothstep(edge - 0.09, edge, hollow) * lies * (1.0 - pool);
	}
	if (pool > 0.02) {
		// The water lies level over the ground's relief: what is below, smoothed, and no grain on top.
		var sum = color;
		var count = 1.0;
		let reach = clamp(0.16 * s.size.y / max(distance, 0.5), 2.0, 26.0);
		for (var k = 0; k < 12; k++) {
			let a = f32(k) * 2.39996;
			let q = p + vec2i(vec2f(cos(a), sin(a) * clamp(-view_dir.z, 0.15, 1.0)) * reach * sqrt((f32(k) + 0.5) / 12.0));
			if (any(q < vec2i(0)) || any(q >= vec2i(s.size.xy))) {
				continue;
			}
			let there = (s.camera_to_world * vec4f(camera_at(q, 0) * flip, 1.0)).xyz;
			if (abs(there.z - world.z) < 0.06 && length(there - world) < 0.8) {
				sum += textureLoad(scene_behind, q, 0).rgb * (1.0 - lost);
				count += 1.0;
			}
		}
		color = mix(color, sum / count, pool * 0.85);
	}
	color *= mix(vec3f(1.0), vec3f(0.64, 0.655, 0.68), damp);
	color = mix(color, color * vec3f(0.60, 0.62, 0.65), max(pool, rim * 0.6));

	// A dull sheen of the sky on everything wet.
	let grazing = pow(1.0 - clamp(-dot(view_dir, normal), 0.0, 1.0), 5.0);
	let around = mix(weather.horizon.rgb, weather.sky.rgb, 0.4) * clamp(0.25 + lum * 2.0, 0.0, 1.0);
	color = mix(color, around, damp * (1.0 - pool) * (0.015 + 0.16 * grazing));

	if (pool > 0.02) {
		var bent = vec3f(0.0, 0.0, 1.0);
		let near = 1.0 - smoothstep(9.0, 22.0, distance);
		if (near > 0.0 && weather.wet.z > 0.0) {
			let slope = rings(world.xy, 0.55, weather.wet.w, weather.wet.z) + rings(world.xy + 3.7, 0.38, weather.wet.w * 1.13, weather.wet.z) * 0.7;
			bent = normalize(bent + vec3f(slope * 0.10 * near, 0.0));
		}
		var direction = reflect(view_dir, bent);
		direction = normalize(vec3f(direction.xy, max(direction.z, 0.02)));
		let sky = sky_towards(direction, mix(weather.horizon.rgb, weather.sky.rgb, smoothstep(0.05, 0.5, direction.z)));
		let noise = fract(52.9829189 * fract(dot(vec2f(p), vec2f(0.06711056, 0.00583715))));
		let mirror = mirrored(world + vec3f(0.0, 0.0, 0.03 + distance * 0.002), direction, noise);
		let fresnel = 0.05 + 0.90 * pow(1.0 - clamp(-dot(view_dir, bent), 0.0, 1.0), 3.0);		// (more than water's: the pools are small)
		let weight = min(fresnel, 0.60) * pool * mix(0.60, 1.0, smoothstep(0.02, 0.20, lum));		// dark places: no mirrors
		color = mix(color, min(mix(sky, mirror.rgb, mirror.a), vec3f(1.5)), weight);
		// The rings themselves catch a little light.
		color += weather.horizon.rgb * clamp(bent.x * 0.5 + bent.y * 0.3, 0.0, 1.0) * pool * 0.5 * clamp(lum * 3.0, 0.1, 1.0);
	}
	color = mix(before, color, clear);
	if (weather.horizon.w > 0.5) { return vec4f(lost, damp, pool, 0.0); }
	// As much as possible by darkening what is there: at edges the samples keep their own colours.
	let ratio = color / max(before, vec3f(1e-3));
	let keep = clamp(min(ratio.r, min(ratio.g, ratio.b)), 0.0, 1.0);
	return vec4f(max(color - before * keep, vec3f(0.0)), keep);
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

@fragment fn ground_pixels(@builtin(position) position : vec4f) -> @location(0) vec4f {
	let p = vec2i(position.xy);
	if (mixed_pixel(p)) { discard; }
	return ground(p, 0);
}

@fragment fn ground_samples(@builtin(position) position : vec4f, @builtin(sample_index) sample : u32) -> @location(0) vec4f {
	let p = vec2i(position.xy);
	if (!mixed_pixel(p)) { discard; }
	return ground(p, i32(sample));
}
)wgsl";

} // namespace wgrhi
