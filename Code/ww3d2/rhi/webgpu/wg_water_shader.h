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
** WebGPU backend: the end of the fixed-function shader for water surfaces (wg_water.cpp); follows FfpShader.
**
** Waves, absorption, foam and glint are those of the Vulkan backend (../vulkan/shaders/rt_water.comp). Instead of tracing
** rays it looks for the reflection and the bottom in the picture drawn so far: what is out of sight can't be mirrored,
** there the sky or the fog's colour steps in.
*/

namespace wgrhi {

// Looks around in the picture drawn so far (group 2: Prepare_Water). Also for the puddles (wg_weather.cpp).
static const char SceneBehindShader[] = R"wgsl(
struct Water {				// WaterConstants in wg_water.cpp
	to_world : mat4x4f,		// from the camera
	view_projection : mat4x4f,
	eye : vec4f,			// w: time (s)
	sun : vec4f,			// towards it, w: 1 if there is one
	sun_color : vec4f,		// w: how deep one sees (m)
	depth : vec4f,			// depth = x + y / distance along the view axis
}
@group(2) @binding(1) var scene_behind : texture_2d<f32>;
@group(2) @binding(2) var<uniform> water : Water;
@group(2) @binding(3) var scene_sampler : sampler;

fn scene_size() -> vec2f { return vec2f(textureDimensions(scene_depth)); }

fn depth_at(uv : vec2f) -> f32 {
	let size = scene_size();
	return textureLoad(scene_depth, vec2i(clamp(uv * size, vec2f(0.0), size - 1.0)), 0).x;
}

fn distance_of(depth : f32) -> f32 { return water.depth.y / min(depth - water.depth.x, -1e-6); }

fn behind_at(uv : vec2f) -> vec3f { return textureSampleLevel(scene_behind, scene_sampler, uv, 0.0).rgb; }

// Place on the picture (0..1) and distance along the view axis.
fn on_picture(world : vec4f) -> vec3f {
	let clip = water.view_projection * world;
	let w = max(clip.w, 1e-5);
	return vec3f(clip.x / w * 0.5 + 0.5, 0.5 - clip.y / w * 0.5, clip.w);
}

fn water_hash(p : vec2f) -> f32 {
	var q = fract(p.xyx * 0.1031);
	q += dot(q, q.yzx + 33.33);
	return fract((q.x + q.y) * q.z);
}

fn water_noise(p : vec2f) -> f32 {
	let i = floor(p);
	let f = fract(p);
	let u = f * f * (3.0 - 2.0 * f);
	return mix(mix(water_hash(i), water_hash(i + vec2f(1.0, 0.0)), u.x), mix(water_hash(i + vec2f(0.0, 1.0)), water_hash(i + vec2f(1.0, 1.0)), u.x), u.y);
}

// The sky in a direction, from the picture: there, or the nearest piece of it above.
fn sky_towards(direction : vec3f, otherwise : vec3f) -> vec3f {
	let place = on_picture(vec4f(direction, 0.0));
	if (place.z <= 1e-4) {
		return otherwise;
	}
	var uv = clamp(place.xy, vec2f(0.001), vec2f(0.999));
	for (var i = 0; i < 16; i++) {
		if (depth_at(uv) >= 1.0) {
			return behind_at(uv);
		}
		if (uv.y <= 0.001) {
			break;
		}
		uv.y = max(uv.y - 0.05, 0.001);
	}
	return otherwise;
}

var<private> mirrored_after : f32;		// how far away it was (m)

// Follows a ray over the picture. Result: the colour it meets, and how much to trust it.
fn mirrored(origin : vec3f, direction : vec3f, noise : f32) -> vec4f {
	var before = 0.0;
	var t = 0.25 * (1.0 + 0.2 * noise);
	for (var i = 0; i < 40; i++) {
		let place = on_picture(vec4f(origin + direction * t, 1.0));
		if (place.z <= 0.05 || any(place.xy < vec2f(0.0)) || any(place.xy > vec2f(1.0))) {
			break;
		}
		let depth = depth_at(place.xy);
		let past = place.z - distance_of(depth);
		if (depth < 1.0 && past > 0.0 && past < max((t - before) * 1.5, 0.4)) {
			var near = before;
			var far = t;
			for (var k = 0; k < 6; k++) {
				let middle = (near + far) * 0.5;
				let there = on_picture(vec4f(origin + direction * middle, 1.0));
				if (there.z > distance_of(depth_at(there.xy))) { far = middle; } else { near = middle; }
			}
			let hit = on_picture(vec4f(origin + direction * far, 1.0)).xy;
			mirrored_after = far;
			let border = min(min(hit.x, 1.0 - hit.x) * 12.0, min(hit.y, 1.0 - hit.y) * 12.0);
			return vec4f(behind_at(hit), clamp(border, 0.0, 1.0));
		}
		before = t;
		t *= 1.2;
	}
	return vec4f(0.0);
}

)wgsl";

static const char WaterShader[] = R"wgsl(
fn wave_slope(place : vec2f, time : f32, far : f32) -> vec2f {
	// (bent a little, or the waves would run in rows)
	let x = place + 2.2 * vec2f(water_noise(place * 0.11 + time * 0.05), water_noise(place * 0.13 + vec2f(37.0, -time * 0.04)));
	var waves = array<vec4f, 6>(		// direction, length, height (m)
		vec4f(0.94, 0.34, 9.0, 0.10), vec4f(0.62, -0.78, 6.3, 0.07), vec4f(-0.37, 0.93, 4.1, 0.045),
		vec4f(0.17, 0.98, 2.7, 0.03), vec4f(0.86, -0.51, 1.1, 0.008), vec4f(-0.71, -0.70, 0.7, 0.005));
	var slope = vec2f(0.0);
	for (var i = 0; i < 6; i++) {
		let wave = waves[i];
		let k = 6.2831853 / wave.z;
		let fade = clamp(1.0 - far / (wave.z * 14.0), 0.0, 1.0);		// short ones first: they would flicker
		slope += wave.xy * (wave.w * k * cos(k * dot(wave.xy, x) - sqrt(9.81 * k) * time) * fade);
	}
	return slope;
}

@fragment fn fragment_water(in : VertexOut) -> @location(0) vec4f {
	var base = shade(in);
	let kind = i32(d.soft.y + 0.5);
	let world = (water.to_world * vec4f(in.view_position, 1.0)).xyz;
	let flat = normalize(cross(dpdx(world), dpdy(world)) + vec3f(0.0, 0.0, 1e-12));
	let above = water.eye.z - world.z;
	if (abs(flat.z) < 0.8 || above < 0.02) {		// steep, or seen from below
		return base;
	}
	let uv = in.position.xy / scene_size();
	let to_surface = world - water.eye.xyz;
	let far = length(to_surface);
	let eye_ray = to_surface / max(far, 1e-4);
	let surface = on_picture(vec4f(world, 1.0)).z;
	let along = far / max(surface, 1e-4);		// metres of ray per metre of depth
	let still = d.soft.z > 0.5;		// a pool
	let slope = wave_slope(world.xy, water.eye.w, far) * select(1.0, 0.2, still);
	let normal = normalize(vec3f(-slope, 1.0));

	// The bottom, shifted by the waves; not where that would show something in front of the water.
	let straight = max(distance_of(depth_at(uv)) - surface, 0.0) * along;
	let shift = vec2f(slope.x, -slope.y) * min(straight, 2.0) * 0.12 / max(surface * 0.25, 1.0);
	var behind_uv = clamp(uv + shift, vec2f(0.001), vec2f(0.999));
	var way = (distance_of(depth_at(behind_uv)) - surface) * along;
	if (way < 0.0) {
		behind_uv = uv;
		way = straight;
	}
	let floor_color = behind_at(behind_uv);
	let transmit = exp(-vec3f(0.45, 0.12, 0.09) * 3.0 / water.sun_color.w * way);
	// (less than a flat mirror: from afar one looks at the waves' near sides)
	let fresnel = 0.02 + select(0.58, 0.78, still) * pow(1.0 - clamp(dot(-eye_ray, normal), 0.0, 1.0), 5.0);
	let clear = select(1.0, fog_factor(in.view_position), d.ps_flags.y != 0);		// far away the fog hides all this
	if (kind == 4) {		// adds its colour to the surface below: only where that shows its own
		let own = (1.0 - dot(transmit, vec3f(1.0 / 3.0))) * (1.0 - fresnel);
		return vec4f(base.rgb * mix(1.0, own, clear), base.a);
	}
	var out_alpha = base.a;
	if (kind == 5) {
		base = vec4f(mix(behind_at(uv), base.rgb, base.a), base.a);
		out_alpha = smoothstep(0.0, 0.3, base.a);
	}
	let refraction = mix(base.rgb, floor_color * vec3f(0.85, 0.97, 1.0), transmit);

	var direction = reflect(eye_ray, normal);
	direction = normalize(vec3f(direction.xy, max(direction.z, 0.02)));
	let sky = sky_towards(direction, select(base.rgb, d.fog_color.rgb, d.ps_flags.y != 0));
	let noise = fract(52.9829189 * fract(dot(floor(in.position.xy), vec2f(0.06711056, 0.00583715))));
	let mirror = mirrored(world + vec3f(0.0, 0.0, 0.02 + far * 0.002), direction, noise);
	var color = mix(refraction, mix(sky, mirror.rgb, mirror.a), fresnel);

	let bottom = way * -eye_ray.z;			// how deep it is there
	let reach = 0.2 + 0.08 * sin(water.eye.w * 0.7 + 6.0 * water_noise(world.xy * 0.15));		// it laps at the shore
	if (bottom < reach && !still) {
		let time = water.eye.w;
		let edge = 1.0 - max(bottom, 0.0) / reach;
		let n = water_noise(world.xy * 2.2 + vec2f(time * 0.35, -time * 0.21)) * 0.6 + water_noise(world.xy * 6.1 - vec2f(time * 0.5, time * 0.4)) * 0.4;
		let foam = smoothstep(0.55, 0.85, n * 0.8 + edge * 0.4) * smoothstep(0.0, 0.5, edge);
		let light = select(vec3f(0.7), vec3f(0.65) + water.sun_color.rgb * 0.35, water.sun.w > 0.5);
		let day = clamp(dot(sky, vec3f(0.299, 0.587, 0.114)) * 1.7, 0.2, 1.0);
		color = mix(color, light * day, foam * 0.7);
	}
	if (water.sun.w > 0.5) {
		let towards = max(dot(direction, water.sun.xyz), 0.0);
		color += water.sun_color.rgb * ((pow(towards, 600.0) * 6.0 + pow(towards, 60.0) * 0.15) * fresnel * 4.0 * (1.0 - mirror.a));
	}
	return vec4f(mix(base.rgb, color, clear), out_alpha);
}
)wgsl";

} // namespace wgrhi
