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
** WebGPU backend: the vertex stage of lit smoke (wg_smoke.cpp). Part of the module of FfpShader (wg_shaders.h).
**
** The light at a corner of the particle, relative to the open air in the sun, for which the pictures were made: what
** the sun's shadow maps leave of the sun, the level's lamps, and coloured the flashes of shots and explosions. The
** rules are those of the Vulkan backend (../vulkan/shaders/ffp_particle.vert), which traces a ray to the sun instead.
*/

namespace wgrhi {

static const char SmokeShader[] = R"wgsl(
struct SmokeLight {
	position : vec4f,		// world, w = where it begins to fall off (m)
	color : vec4f,			// w = where it ends
	spot : vec4f,			// direction it shines in, w = cosine of half its angle (-2: to all sides)
}
struct Smoke {				// must match SmokeConstants in wg_smoke.cpp
	camera_to_world : mat4x4f,
	cascades : array<mat4x4f, 3>,
	sky : vec4f,
	sun : vec4f,			// w: 0 no sun, 1 sun without shadow maps, 2 with them
	spread : vec4f,			// how far apart the maps are compared (their coordinates), depth offset
	count : vec4u,			// lamps, flashes after them
	lights : array<SmokeLight, 144>,
}
@group(2) @binding(1) var<uniform> smoke : Smoke;
@group(2) @binding(2) var smoke_maps : texture_depth_2d_array;		// per cascade: level geometry, everything else
@group(2) @binding(3) var smoke_sampler : sampler_comparison;

fn sun_reaches(world : vec3f) -> f32 {
	for (var i = 0; i < 3; i++) {
		let p = (smoke.cascades[i] * vec4f(world, 1.0)).xyz;
		let edge = max(abs(p.x), abs(p.y));
		if (edge >= 0.97) {
			continue;
		}
		let uv = vec2f(p.x * 0.5 + 0.5, 0.5 - p.y * 0.5);
		let depth = p.z - smoke.spread.w;
		var sum = 0.0;
		for (var k = 0; k < 4; k++) {		// four places around it: no hard jump as smoke drifts out of a shadow
			let at = uv + vec2f(f32(k & 1) - 0.5, f32(k >> 1) - 0.5) * smoke.spread[i];
			sum += textureSampleCompareLevel(smoke_maps, smoke_sampler, at, i * 2, depth) *
				textureSampleCompareLevel(smoke_maps, smoke_sampler, at, i * 2 + 1, depth);
		}
		return mix(sum * 0.25, 1.0, select(0.0, smoothstep(0.8, 0.97, edge), i == 2));
	}
	return 1.0;
}

fn smoke_light(light : SmokeLight, world : vec3f) -> vec3f {
	let to_light = light.position.xyz - world;
	let distance = length(to_light);
	if (distance >= light.color.w) {
		return vec3f(0.0);
	}
	var strength = clamp((light.color.w - distance) / max(light.color.w - light.position.w, 1e-3), 0.0, 1.0);
	if (light.spot.w > -1.5) {
		strength *= clamp((dot(light.spot.xyz, -to_light / max(distance, 1e-3)) - light.spot.w) / max(1.0 - light.spot.w, 1e-3), 0.0, 1.0);
	}
	return light.color.rgb * strength;
}

@vertex fn vertex_smoke(in : VertexIn) -> VertexOut {
	var out = transformed(in);
	let luma = vec3f(0.299, 0.587, 0.114);
	let world = (smoke.camera_to_world * vec4f(out.view_position, 1.0)).xyz;
	let has_sun = smoke.sun.w > 0.5;
	let reference = max(dot(smoke.sky.rgb + select(vec3f(0.0), smoke.sun.rgb, has_sun), luma), 0.05);
	var light = smoke.sky.rgb;
	if (smoke.sun.w > 1.5) {
		light += smoke.sun.rgb * sun_reaches(world);
	} else if (has_sun) {
		light += smoke.sun.rgb;
	}
	for (var i = 0u; i < smoke.count.x; i++) {
		light += smoke_light(smoke.lights[i], world);
	}
	var flash = vec3f(0.0);
	for (var i = 0u; i < smoke.count.y; i++) {
		flash += smoke_light(smoke.lights[smoke.count.x + i], world);
	}
	let base = clamp(dot(light, luma) / reference, 0.25, 1.5);
	out.diffuse = vec4f(out.diffuse.rgb * min(vec3f(base) + flash / reference, vec3f(max(base, 1.35))), out.diffuse.a);
	return out;
}
)wgsl";

} // namespace wgrhi
