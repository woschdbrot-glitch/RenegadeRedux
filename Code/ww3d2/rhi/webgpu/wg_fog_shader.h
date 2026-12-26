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
** WebGPU backend: fog that light shows up in (wg_fog.cpp). Rules and values follow the Vulkan backend
** (../vulkan/shaders/rt_volumetric.comp); that one traces a few random rays to the sun and the lamps instead.
*/

namespace wgrhi {

static const char FogShader[] = R"wgsl(
struct Lamp {
	position : vec4f,		// world, w = where it begins to fall off (m)
	color : vec4f,			// w = where it ends
	spot : vec4f,			// direction it shines in, w = cosine of half its angle (-2: to all sides)
}
struct Fog {				// must match FogConstants in wg_fog.cpp
	camera_to_world : mat4x4f,
	cascades : array<mat4x4f, 3>,
	projection : vec4f,		// _11, _22, _34 (the way the camera looks along z), _43
	size : vec4f,			// width, height, |_33|, size of one step of the target's colours
	eye : vec4f,			// w: depth offset in the shadow maps
	sun : vec4f,			// towards it, w: 1 = there is one
	sun_color : vec4f,
	color : vec4f,			// what the level's own fog fades to, w: 1 = it has some
	medium : vec4f,			// density per metre, strength of the light, distance where it ends, steps
}
@group(0) @binding(0) var<uniform> f : Fog;
@group(0) @binding(1) var scene_depth : texture_2d<f32>;
@group(0) @binding(2) var shadow_maps : texture_depth_2d_array;		// per cascade: level geometry, everything else
@group(0) @binding(3) var shadow_sampler : sampler_comparison;
@group(0) @binding(4) var half_fog : texture_2d<f32>;				// fragment_apply only
@group(0) @binding(5) var<storage, read> lamps : array<Lamp>;
// Per field of the picture (16 x 9) where its list begins, and at last where the last one ends; then the lists of lamps.
@group(0) @binding(6) var<storage, read> fields : array<u32>;

@vertex fn vertex_main(@builtin(vertex_index) i : u32) -> @builtin(position) vec4f {
	return vec4f(f32((i << 1u) & 2u) * 2.0 - 1.0, 1.0 - f32(i & 2u) * 2.0, 0.0, 1.0);
}

// The way from the eye through the pixel, 1 long along the view direction.
fn ray_at(p : vec2i) -> vec3f {
	let ndc = vec2f(2.0 * f32(p.x) / f.size.x - 1.0, 1.0 - 2.0 * f32(p.y) / f.size.y);
	return vec3f(ndc / f.projection.xy, f.projection.z);
}

// Metres of fog between the eye and what the pixel shows.
fn fog_length(p : vec2i, ray_length : f32) -> f32 {
	let depth = textureLoad(scene_depth, p, 0).x;
	if (depth >= 1.0) {
		return f.medium.z;
	}
	return min(f.projection.w / min(depth - f.size.z, -1e-7) * ray_length, f.medium.z);
}

// Henyey-Greenstein: how much of the light goes on in a direction.
fn phase(cos_angle : f32, g : f32) -> f32 {
	let d = max(1.0 + g * g - 2.0 * g * cos_angle, 1e-4);
	return (1.0 - g * g) / (12.5663706 * d * sqrt(d));
}

fn sun_reaches(world : vec3f) -> f32 {
	for (var i = 0; i < 3; i++) {
		let p = (f.cascades[i] * vec4f(world, 1.0)).xyz;
		let edge = max(abs(p.x), abs(p.y));
		if (edge < 0.97) {
			let uv = vec2f(p.x * 0.5 + 0.5, 0.5 - p.y * 0.5);
			let open = textureSampleCompareLevel(shadow_maps, shadow_sampler, uv, i * 2, p.z - f.eye.w) *
				textureSampleCompareLevel(shadow_maps, shadow_sampler, uv, i * 2 + 1, p.z - f.eye.w);
			return mix(open, 1.0, select(0.0, smoothstep(0.8, 0.97, edge), i == 2));
		}
	}
	return 1.0;
}

// What a lamp adds between a and b metres from the eye, within its reach.
fn lamp_light(lamp : Lamp, direction : vec3f, end : f32, jitter : f32) -> vec3f {
	let to_lamp = lamp.position.xyz - f.eye.xyz;
	let nearest = dot(to_lamp, direction);
	let square = lamp.color.w * lamp.color.w - dot(to_lamp, to_lamp) + nearest * nearest;
	if (square <= 0.0) {
		return vec3f(0.0);
	}
	let a = max(nearest - sqrt(square), 0.0);
	let b = min(nearest + sqrt(square), end);
	if (b <= a) {
		return vec3f(0.0);
	}
	const COUNT = 6;
	var sum = 0.0;
	for (var i = 0; i < COUNT; i++) {
		let t = mix(a, b, (f32(i) + jitter) / f32(COUNT));
		let away = to_lamp - direction * t;
		let distance = max(length(away), 1e-3);
		var strength = clamp((lamp.color.w - distance) / max(lamp.color.w - lamp.position.w, 1e-3), 0.0, 1.0);
		if (lamp.spot.w > -1.5) {
			strength *= clamp((dot(lamp.spot.xyz, -away / distance) - lamp.spot.w) / max(1.0 - lamp.spot.w, 1e-3), 0.0, 1.0);
		}
		sum += strength * phase(dot(direction, away / distance), 0.2) * exp(-f.medium.x * t);
	}
	return lamp.color.rgb * (sum * f.medium.x * (b - a) / f32(COUNT));
}

// First at half the size: the light on the way to the eye, and in a what the fog leaves of the picture.
@fragment fn fragment_march(@builtin(position) position : vec4f) -> @location(0) vec4f {
	let cell = vec2i(position.xy);
	let p = min(cell * 2, vec2i(f.size.xy) - 1);
	let ray = ray_at(p);
	let ray_length = length(ray);
	let end = fog_length(p, ray_length);
	if (end <= 0.05) {
		return vec4f(0.0, 0.0, 0.0, 1.0);
	}
	let direction = (f.camera_to_world * vec4f(ray / ray_length, 0.0)).xyz;
	// Nine different offsets in each block of 3 x 3; the filter in fragment_apply always averages whole blocks.
	let order = array<f32, 9>(0.0, 5.0, 7.0, 3.0, 8.0, 1.0, 6.0, 2.0, 4.0);
	let jitter = (order[(cell.y % 3) * 3 + cell.x % 3] + 0.5) / 9.0;

	let sun_phase = select(0.0, phase(dot(direction, f.sun.xyz), 0.4), f.sun.w > 0.5);
	let steps = i32(f.medium.w);
	var left = 1.0;
	var sun = 0.0;
	for (var k = 0; k < steps; k++) {
		let u = (f32(k) + jitter) / f32(steps);		// closer together near the eye
		let world = f.eye.xyz + direction * (end * u * u);
		let density = f.medium.x * clamp(exp(-0.015 * (world.z - f.eye.z)), 0.25, 4.0);
		let absorbed = 1.0 - exp(-density * end * f32(2 * k + 1) / f32(steps * steps));
		if (sun_phase > 0.0) {
			sun += left * absorbed * sun_reaches(world);
		}
		left *= 1.0 - absorbed;
	}
	let luma = dot(f.color.rgb, vec3f(0.299, 0.587, 0.114));
	let tint = select(vec3f(1.0), mix(vec3f(1.0), f.color.rgb / max(luma, 0.02), 0.5), f.color.w > 0.5);
	var light = f.sun_color.rgb * (sun * sun_phase);
	let field = min(u32(p.x) * 16u / u32(f.size.x), 15u) + 16u * min(u32(p.y) * 9u / u32(f.size.y), 8u);
	let list_end = fields[field + 1u];
	for (var i = fields[field]; i < list_end; i++) {
		light += lamp_light(lamps[fields[i]], direction, end, jitter);
	}
	return vec4f(light * tint * f.medium.y, left);
}

// Then onto the picture (blended: this + picture * a), leaving out neighbours at another distance.
@fragment fn fragment_apply(@builtin(position) position : vec4f) -> @location(0) vec4f {
	let p = vec2i(position.xy);
	let here = fog_length(p, length(ray_at(p)));
	let last = vec2i(textureDimensions(half_fog)) - 1;
	let base = p / 2;
	let part = vec2f(p & vec2i(1)) * 0.5;
	let wx = array<f32, 4>(1.0 - part.x, 1.0, 1.0, part.x);		// three pixels wide, so it holds each offset once
	let wy = array<f32, 4>(1.0 - part.y, 1.0, 1.0, part.y);
	var sum = vec4f(0.0);
	var total = 0.0;
	for (var y = 0; y < 4; y++) {
		for (var x = 0; x < 4; x++) {
			let q = clamp(base + vec2i(x, y) - 1, vec2i(0), last);
			let there = fog_length(q * 2, length(ray_at(q * 2)));
			let w = wx[x] * wy[y] * (exp(-abs(there - here) / (here * 0.05 + 0.1)) + 1e-4);
			sum += textureLoad(half_fog, q, 0) * w;
			total += w;
		}
	}
	let fog = sum / max(total, 1e-9);
	// Half a step of noise against bands in the dark.
	let noise = (fract(52.9829189 * fract(dot(vec2f(p), vec2f(0.06711056, 0.00583715)))) - 0.5) * f.size.w;
	// Without fog of its own, a level only gets the light, and nothing darker.
	if (f.color.w < 0.5) {
		return vec4f(max(fog.rgb + noise, vec3f(0.0)), 1.0);
	}
	return vec4f(max(fog.rgb + f.color.rgb * (1.0 - fog.a) + noise, vec3f(0.0)), fog.a);
}
)wgsl";

} // namespace wgrhi
