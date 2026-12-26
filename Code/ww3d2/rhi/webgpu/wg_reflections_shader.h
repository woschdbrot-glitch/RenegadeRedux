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
** WebGPU backend: reflections on metal, polished floors and glass (wg_reflections.cpp). Follows ShadingHeader and
** SceneBehindShader. How much each reflects is as in the Vulkan backend (../vulkan/shaders/rt_reflect.comp).
*/

namespace wgrhi {

static const char ReflectionShader[] = R"wgsl(
@group(2) @binding(0) var scene_depth : texture_2d<f32>;
@group(1) @binding(0) var half_mirror : texture_2d<f32>;		// apply only: what fragment_find found

// The surface is in a of the marks (fragment_marked): 0 water, 1 nothing, between them metal, polished, glass.
const NONE = 0;
const METAL = 1;
const POLISHED = 2;
const GLASS = 3;

fn surface_of(marks : vec4f) -> i32 {
	if (marks.b == 0.0 || marks.a < 0.55 || marks.a > 0.95) { return NONE; }
	return select(select(GLASS, POLISHED, marks.a > 0.65), METAL, marks.a > 0.75);
}

struct Place { world : vec3f, normal : vec3f, view_dir : vec3f, distance : f32 }

fn place_at(p : vec2i, sample : i32) -> Place {
	let at = camera_at(p, sample);
	let flip = vec3f(1.0, 1.0, s.projection.z);
	let world = (s.camera_to_world * vec4f(at * flip, 1.0)).xyz;
	let normal = (s.camera_to_world * vec4f(normal_at(p, at, sample) * flip, 0.0)).xyz;
	let way = world - s.camera_to_world[3].xyz;
	let distance = length(way);
	return Place(world, normalize(normal), way / max(distance, 1e-4), distance);
}

// At half the size: what the mirror ray meets in the picture. The colour is multiplied by a: how much of it shows.
@fragment fn fragment_find(@builtin(position) position : vec4f) -> @location(0) vec4f {
	let cell = vec2i(position.xy);
	let p = min(cell * 2, vec2i(s.size.xy) - 1);
	let kind = surface_of(textureLoad(marks_image, p, 0));
	if (kind == NONE) {
		return vec4f(0.0);
	}
	let here = place_at(p, 0);
	// Roughness: 16 directions, one for each pixel of a 4x4 block; fragment_apply averages over the block.
	let order = array<i32, 16>(0, 8, 2, 10, 12, 4, 14, 6, 3, 11, 1, 9, 15, 7, 13, 5);
	let turn = f32(order[(cell.y & 3) * 4 + (cell.x & 3)]) + 0.5;
	let radius = select(select(0.02, 0.05, kind == POLISHED), 0.16, kind == METAL) * sqrt(turn / 16.0);
	let t = normalize(select(cross(here.normal, vec3f(1.0, 0.0, 0.0)), cross(here.normal, vec3f(0.0, 0.0, 1.0)), abs(here.normal.z) < 0.9));
	let b = cross(here.normal, t);
	let normal = normalize(here.normal + (t * cos(turn * 2.39996) + b * sin(turn * 2.39996)) * radius);
	var direction = reflect(here.view_dir, normal);
	direction = normalize(direction + here.normal * max(0.02 - dot(direction, here.normal), 0.0));

	let mirror = mirrored(here.world + here.normal * (0.02 + here.distance * 0.002), direction, turn / 16.0);
	if (mirror.a > 0.0) {
		let shows = mirror.a / (1.0 + mirrored_after * 0.12);		// brushed, worn: only what is close shows
		return vec4f(min(mirror.rgb, vec3f(4.0)) * shows, shows);
	}
	// The sky, if it can be seen in that direction. What else lies outside the picture is not known.
	let far = on_picture(vec4f(direction, 0.0));
	if (far.z <= 1e-4 || far.x <= 0.0 || far.x >= 1.0 || far.y >= 1.0) {
		return vec4f(0.0);
	}
	let uv = vec2f(far.x, max(far.y, 0.001));
	if (depth_at(uv) < 1.0) {
		return vec4f(0.0);
	}
	let shows = clamp(min(far.x, 1.0 - far.x) * 12.0, 0.0, 1.0);
	return vec4f(min(behind_at(uv), vec3f(4.0)) * shows, shows);
}

// Onto the picture (blended: this + picture * a).
fn reflection(p : vec2i, sample : i32) -> vec4f {
	const NOTHING = vec4f(0.0, 0.0, 0.0, 1.0);
	let kind = surface_of(textureLoad(marks_image, p, sample));
	if (kind == NONE) {
		return NOTHING;
	}
	let depth = view_distance(textureLoad(depth_image, p, sample));
	let last = vec2i(textureDimensions(half_mirror)) - 1;
	var sum = vec4f(0.0);
	var total = 0.0;
	for (var i = 0; i < 16; i++) {
		let q = clamp(p / 2 + vec2i(i & 3, i >> 2u) - 1, vec2i(0), last);
		let at = min(q * 2, vec2i(s.size.xy) - 1);
		if (surface_of(textureLoad(marks_image, at, 0)) == kind) {
			let w = exp(-abs(view_distance(textureLoad(depth_image, at, 0)) - depth) / (depth * 0.05 + 0.05));
			sum += textureLoad(half_mirror, q, 0) * w;
			total += w;
		}
	}
	if (total < 0.01 || sum.a <= 0.0) {
		return NOTHING;
	}
	let mirror = sum.rgb / sum.a;
	let shows = sum.a / total;
	if (s.params.w > 0.5) { return vec4f(mirror * shows, 0.0); }			// OPENW3D_REFLECTION_DEBUG

	let here = place_at(p, sample);
	let own = textureLoad(scene_behind, p, 0).rgb;
	let grazing = pow(1.0 - clamp(-dot(here.view_dir, here.normal), 0.0, 1.0), 5.0);
	let least = select(select(0.06, 0.03, kind == POLISHED), 0.14, kind == METAL);
	let most = select(select(0.3, 0.16, kind == POLISHED), 0.2, kind == METAL);
	// Something much brighter than a dark surface would look like a mirror.
	let dark = mix(0.35, 1.0, smoothstep(0.02, 0.25, dot(own, vec3f(0.299, 0.587, 0.114))));
	let weight = min(least + (1.0 - least) * grazing, most) / (1.0 + here.distance * 0.01) * select(dark, mix(dark, 1.0, 0.4), kind == GLASS) * shows;
	let tint = select(vec3f(1.0), mix(vec3f(1.0), own / max(max(own.r, max(own.g, own.b)), 0.05), 0.6), kind == METAL);
	return vec4f(mirror * tint * weight, 1.0 - weight);
}

@fragment fn reflection_pixels(@builtin(position) position : vec4f) -> @location(0) vec4f {
	let p = vec2i(position.xy);
	if (mixed_pixel(p)) { discard; }
	return reflection(p, 0);
}

@fragment fn reflection_samples(@builtin(position) position : vec4f, @builtin(sample_index) sample : u32) -> @location(0) vec4f {
	let p = vec2i(position.xy);
	if (!mixed_pixel(p)) { discard; }
	return reflection(p, i32(sample));
}
)wgsl";

} // namespace wgrhi
