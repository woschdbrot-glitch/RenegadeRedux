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
** WebGPU backend: shaders of the grass (wg_grass.cpp) and of the leaves of trees and bushes (wg_trees.cpp). The same
** rules as ../vulkan/shaders/grass.vert, grass.frag, tree.vert and tree.frag, without motion vectors.
** SceneMarks (wg_shadow_shaders.h): r = the sun's share of the light, g = how little fog is in front, b = 0.25 grass or
** 0.75 leaves, a = 0: rain leaves them as they are.
*/

namespace wgrhi {

#define PLANT_COMMON R"wgsl(
struct Marked { @location(0) color : vec4f, @location(1) mark : vec4f }

fn luma(c : vec3f) -> f32 { return dot(c, vec3f(0.299, 0.587, 0.114)); }

// 1 no fog .. 0 only fog. fog: start, end, density, mode (+ 4 by range)
fn clear_of_fog(fog : vec4f, view_position : vec3f) -> f32 {
	let d = select(abs(view_position.z), length(view_position), fog.w >= 4.0);
	let mode = i32(fog.w + 0.5) & 3;
	var clear = 1.0;
	if (mode == 3) {
		clear = (fog.y - d) / max(fog.y - fog.x, 1e-6);
	} else if (mode == 1) {
		clear = exp(-fog.z * d);
	} else if (mode == 2) {
		clear = exp(-(fog.z * d) * (fog.z * d));
	}
	return clamp(clear, 0.0, 1.0);
}
)wgsl"

// One instance is a tuft of 8 blades. A blade is a bent strip of a few joints and a tip; everything about it comes from
// the tuft's random seed. The tuft takes its colour (and whether it grows at all) from the ground texture at its root,
// and the level's baked light from the ground's vertices.
static const char GrassShader[] = PLANT_COMMON R"wgsl(
struct Kind { shape : vec4f, tint : vec4f }		// shape: height, green low, green high
struct Grass {					// must match GrassConstants in wg_grass.cpp
	view : mat4x4f,
	proj : mat4x4f,
	eye : vec4f,				// w = time
	limits : vec4f,				// distance limit, full density distance
	screen : vec4f,				// NDC offset, height of a pixel at 1 m
	fog_color : vec4f,
	fog : vec4f,
	sun : vec4f,				// towards the sun, w = 1 valid
	kinds : array<Kind, 8>,
}
@group(0) @binding(0) var<uniform> g : Grass;
@group(1) @binding(0) var ground : texture_2d<f32>;
@group(1) @binding(1) var ground_sampler : sampler;

struct In {
	@builtin(vertex_index) vertex : u32,	// level of detail * 128 + blade * 16 + corner
	@location(0) position : vec3f,
	@location(1) normal : vec4i,
	@location(2) uv : vec2f,
	@location(3) color_bgra : vec4f,		// the ground's vertex colour, a = how much grass
	@location(4) random : vec2u,			// rank in the cell's drawing order, seed
}

struct Out {
	@builtin(position) position : vec4f,
	@location(0) color : vec4f,				// w = fog factor
	@location(1) normal : vec3f,
	@location(2) to_eye : vec3f,
}

var<private> state : u32;

fn rnd() -> f32 {
	state = state * 747796405u + 2891336453u;
	let word = ((state >> ((state >> 28u) + 4u)) ^ state) * 277803737u;
	return f32((word >> 22u) ^ word) * (1.0 / 4294967296.0);
}

// Horizontal push of the wind on a blade tip: gusts that travel over the field, and flutter.
fn wind(at : vec2f, t : f32, phase : f32) -> vec2f {
	let dir = vec2f(0.83, 0.56);
	let side = vec2f(-dir.y, dir.x);
	let along = dot(at, dir);
	let across = dot(at, side);
	var gust = sin(along * 0.35 - t * 1.5 + sin(across * 0.21 + t * 0.3) * 1.4) * 0.5 + 0.5;
	gust *= 0.6 + 0.4 * sin(along * 0.11 - t * 0.6);
	let flutter = sin(t * (3.1 + phase) + phase * 40.0);
	return dir * (0.10 + 0.38 * gust) + side * flutter * 0.06 + dir * flutter * 0.05;
}

@vertex fn vertex_main(in : In) -> Out {
	let blade = (in.vertex % 128u) / 16u;
	let corner = in.vertex % 16u;
	let segments = array<f32, 3>(4.0, 2.0, 1.0)[min(in.vertex / 128u, 2u)];
	let t = f32(corner / 2u) / segments;				// 0 root .. 1 tip
	let side = select(select(-1.0, 1.0, (corner & 1u) != 0u), 0.0, t >= 1.0);
	let kind = g.kinds[clamp(in.normal.w, 0, 7)];
	let ground_color = in.color_bgra.bgra;

	var out : Out;
	out.position = vec4f(2.0, 2.0, 2.0, 1.0);		// nothing: outside the view
	out.normal = vec3f(0.0, 0.0, 1.0);
	out.to_eye = vec3f(0.0, 0.0, 1.0);

	let dist = length(in.position - g.eye.xyz);
	var keep = select(pow(g.limits.y / max(dist, 1e-3), 1.35), 1.0, dist <= g.limits.y);
	keep *= 1.0 - smoothstep(g.limits.x * 0.7, g.limits.x, dist);
	let rank = f32(in.random.x) / 65535.0;
	var grow = clamp((keep * 1.15 - rank) / 0.15, 0.0, 1.0);
	if (grow <= 0.0 || ground_color.a < 0.1) {
		return out;
	}

	// The ground here: about 48 texels across the texture.
	let lod = max(log2(f32(textureDimensions(ground, 0).x)) - 5.6, 0.0);
	let soil = textureSampleLevel(ground, ground_sampler, in.uv, lod).rgb;
	let brightness = max(luma(soil), 0.02);
	let green = (soil.g - (soil.r + soil.b) * 0.5) / brightness;
	let amount = smoothstep(kind.shape.y, kind.shape.z, green) * smoothstep(0.3, 0.8, ground_color.a);
	state = in.random.y * 7919u + 17u;
	if (amount < rnd()) {
		return out;
	}
	grow *= 0.55 + 0.45 * amount;

	state = in.random.y * 104729u + blade * 1299709u + 11u;
	_ = rnd();
	let normal = normalize(vec3f(in.normal.xyz));
	let angle = (f32(blade) + rnd()) * (6.2831853 / 8.0) + f32(in.random.y & 1023u) * 0.0061;
	let out_dir = vec2f(cos(angle), sin(angle));
	let spread = sqrt(rnd()) * 0.19;
	var root = in.position + vec3f(out_dir * spread, 0.0);
	root.z -= (normal.x * out_dir.x + normal.y * out_dir.y) * spread / max(normal.z, 0.3);	// stay on the slope
	root.z -= 0.015;

	// Patches of taller and shorter grass, then every blade its own length.
	let at = in.position.xy;
	let patches = sin(at.x * 0.9 + sin(at.y * 0.7) * 1.7) * sin(at.y * 0.8 + sin(at.x * 0.5) * 1.3);
	let tall = rnd();
	let height = kind.shape.x * grow * (0.55 + 0.75 * tall * tall + 0.3 * rnd()) * (1.0 + 0.28 * patches);
	let lean = (0.25 + 0.75 * rnd()) * (0.5 + 0.5 * tall);

	let bend_angle = angle + (rnd() - 0.5) * 2.2;
	let phase = rnd();
	let up = normalize(mix(vec3f(0.0, 0.0, 1.0), normal, 0.35));
	let bend = vec2f(cos(bend_angle), sin(bend_angle)) * lean + wind(root.xy, g.eye.w, phase);

	// Quadratic arch; leaning further lowers the tip so the blade keeps its length.
	let curve = t * t;
	let drop = 1.0 / sqrt(1.0 + dot(bend, bend) * 0.8);
	var point = root + up * (height * (t - 0.22 * lean * curve) * drop) + vec3f(bend * height * curve, 0.0);

	// Width: across the bend, turned a little towards the viewer; never thinner than about a pixel, and wider where
	// distance has thinned out the tufts.
	let tangent = normalize(up * ((1.0 - 0.44 * lean * t) * drop) + vec3f(bend * 2.0 * t, 0.0) + vec3f(0.0, 0.0, 1e-3));
	let to_eye = normalize(g.eye.xyz - point);
	var across = normalize(vec3f(-bend.y + 1e-4, bend.x, 0.0));
	var facing = cross(tangent, to_eye);
	facing = select(across, facing / max(length(facing), 1e-6), dot(facing, facing) > 1e-6);
	facing = select(facing, -facing, dot(facing, across) < 0.0);
	across = normalize(mix(across, facing, 0.45));
	var half_width = (0.0055 + 0.0045 * rnd()) * (0.7 + 0.3 * kind.shape.x / 0.3) * min(1.0 / sqrt(max(keep, 0.05)), 3.2);
	half_width = max(half_width, dist * g.screen.z * 0.55);
	half_width *= (1.0 - 0.75 * t * t) * min(grow * 2.0, 1.0);
	point += across * side * half_width;

	// Colour: the ground's hue pulled towards green, dark at the root where blades shade each other.
	var base = mix(soil, kind.tint.rgb * brightness, 0.68);
	let dry = smoothstep(0.88, 1.0, rnd());
	base = mix(base, vec3f(1.25, 1.05, 0.55) * brightness, dry * 0.6);
	base *= 0.85 + 0.35 * rnd();
	var shade = mix(0.40, 1.65, pow(t, 0.8));
	shade = mix(shade, 1.1, smoothstep(0.35, 0.95, dist / g.limits.x));	// far away: the ground's own brightness

	let view_position = (g.view * vec4f(point, 1.0)).xyz;
	let clip = g.proj * vec4f(view_position, 1.0);
	out.position = vec4f(clip.xy + g.screen.xy * clip.w, clip.zw);
	out.color = vec4f(base * ground_color.rgb * shade, clear_of_fog(g.fog, view_position));
	out.normal = normalize(cross(across, tangent) + across * side * 0.5);
	out.to_eye = to_eye;
	return out;
}

// The colour already has the ground's baked light; the sun's direction only varies it: blades seen against the sun glow,
// those facing it catch a soft sheen.
fn blade_color(in : Out) -> vec4f {
	var color = in.color.rgb;
	if (g.sun.w > 0.5) {
		let to_eye = normalize(in.to_eye);
		var n = normalize(in.normal);
		n = select(n, -n, dot(n, to_eye) < 0.0);
		let facing = dot(n, g.sun.xyz);
		let through = pow(max(dot(to_eye, -g.sun.xyz), 0.0), 3.0);		// looking towards the sun
		let light = 0.82 + 0.30 * max(facing, 0.0) + 0.16 * max(-facing, 0.0) + 0.35 * through;
		let sheen = pow(max(dot(n, normalize(to_eye + g.sun.xyz)), 0.0), 24.0) * 0.18;
		color = color * light + vec3f(sheen) * dot(color, vec3f(0.333));
	}
	return vec4f(mix(g.fog_color.rgb, clamp(color, vec3f(0.0), vec3f(1.0)), in.color.a), 1.0);
}

@fragment fn fragment_main(in : Out) -> @location(0) vec4f { return blade_color(in); }

@fragment fn fragment_marked(in : Out) -> Marked {
	return Marked(blade_color(in), vec4f(0.5 * in.color.a, in.color.a, 0.25, 0.0));
}
)wgsl";

// Leaves: the level's own leaf cards, made fuller. The whole tree's sway is in 'world'; here the branches and leaves move
// a little on top of it. The sun lights them softly from the crown's outside in, and shines through them when looking
// towards it.
static const char TreeShader[] = PLANT_COMMON R"wgsl(
struct Tree {					// must match TreeConstants in wg_trees.cpp
	view : mat4x4f,
	proj : mat4x4f,
	world : mat4x4f,			// with the tree's sway
	eye : vec4f,				// w = time (s)
	motion : vec4f,				// branch sway (m, at the tips), leaf flutter (m), 1 = several samples per pixel
	screen : vec4f,				// NDC offset, how much of the sun a shadow takes away, 1 a snowy conifer / 2 a green one
	fog_color : vec4f,
	fog : vec4f,
	sun : vec4f,				// towards the sun, w = 1: the engine lights this tree with it
	sun_color : vec4f,			// rgb, w = how much light comes through the leaves
	ambient : vec4f,			// rgb, w = the alpha test's reference (0..1)
	light_position : array<vec4f, 3>,	// world position, or the direction towards a directional light; w = 0 none, 1 point, 3 directional
	light_color : array<vec4f, 3>,		// w = range
	light_attenuation : array<vec4f, 3>,
	tint : vec4f,				// material colour
	cover : array<vec4f, 2>,	// per mip: factor on its alpha, so that leaves do not get thin in the distance
}
@group(0) @binding(0) var<uniform> tree : Tree;
@group(1) @binding(0) var leaves : texture_2d<f32>;
@group(1) @binding(2) var leaves_sampler : sampler;

struct In {
	@location(0) position : vec3f,
	@location(1) normal : vec4f,			// away from the middle of the crown
	@location(2) uv : vec2f,
	@location(3) shape : vec4f,				// how open to the sky, branch's phase, how far out on the branch, 0
}

struct Out {
	@builtin(position) position : vec4f,
	@location(0) uv : vec2f,
	@location(1) normal : vec3f,
	@location(2) light : vec4f,				// ambient and lamps; w = how much sun gets this deep into the crown
	@location(3) to_eye : vec3f,
	@location(4) clear : f32,				// fog
	@location(5) point : vec3f,				// from the eye
}

// The grass's gusts, slower for something bigger.
fn gust(at : vec2f, t : f32) -> f32 {
	let along = dot(at, vec2f(0.83, 0.56));
	let across = dot(at, vec2f(-0.56, 0.83));
	let g = sin(along * 0.35 - t * 1.5 + sin(across * 0.21 + t * 0.3) * 1.4) * 0.5 + 0.5;
	return g * (0.6 + 0.4 * sin(along * 0.11 - t * 0.6));
}

fn sway(at : vec3f, n : vec3f, t : f32, phase : f32, far : f32, near : f32) -> vec3f {
	let g = gust(at.xy, t);
	let beat = t * (1.1 + phase * 0.7) + phase * 40.0;
	let branch = vec3f(0.83, 0.56, 0.0) * (g - 0.35) * 0.7 + vec3f(0.0, 0.0, 1.0) * sin(beat) * (0.25 + 0.55 * g) +
		vec3f(-0.56, 0.83, 0.0) * sin(beat * 0.83 + 1.7) * 0.3;
	let shiver = sin(t * (6.0 + phase * 2.5) + dot(at, vec3f(3.1, 2.7, 3.7))) * (0.35 + 0.65 * g);
	return branch * tree.motion.x * far * far + n * shiver * tree.motion.y * far * near;
}

@vertex fn vertex_main(in : In) -> Out {
	let at = (tree.world * vec4f(in.position, 1.0)).xyz;
	let n = normalize((tree.world * vec4f(in.normal.xyz, 0.0)).xyz + vec3f(0.0, 0.0, 1e-4));
	let near = 1.0 - smoothstep(35.0, 70.0, length(at - tree.eye.xyz));
	let point = at + sway(at, n, tree.eye.w, in.shape.y, in.shape.z, near);
	var to_eye = tree.eye.xyz - point;
	to_eye /= max(length(to_eye), 1e-3);
	let open = in.shape.x;
	var light = tree.ambient.rgb * open * (0.85 + 0.25 * n.z);
	for (var i = 0; i < 3; i++) {
		let kind = i32(tree.light_position[i].w + 0.5);
		if (kind == 0) {
			continue;
		}
		var l = tree.light_position[i].xyz;
		var reach = 1.0;
		if (kind != 3) {
			l -= point;
			let d = length(l);
			if (d > tree.light_color[i].w) {
				continue;
			}
			l /= max(d, 1e-4);
			reach = 1.0 / max(tree.light_attenuation[i].x + tree.light_attenuation[i].y * d + tree.light_attenuation[i].z * d * d, 1e-3);
		}
		let through = pow(max(dot(to_eye, -l), 0.0), 4.0) * tree.sun_color.w * 0.6;
		light += tree.light_color[i].rgb * min(reach, 1.0) * (max((dot(n, l) + 0.35) / 1.35, 0.0) * open + through);
	}
	let view_position = (tree.view * vec4f(point, 1.0)).xyz;
	let clip = tree.proj * vec4f(view_position, 1.0);
	var out : Out;
	out.position = vec4f(clip.xy + tree.screen.xy * clip.w, clip.zw);
	out.uv = in.uv;
	out.normal = n;
	out.light = vec4f(light * tree.tint.rgb, open);
	out.to_eye = to_eye;
	out.clear = clear_of_fog(tree.fog, view_position);
	out.point = point - tree.eye.xyz;
	return out;
}

fn noise(p : vec2f) -> f32 {
	let c = floor(p);
	var f = fract(p);
	f = f * f * (3.0 - 2.0 * f);
	let k = vec2f(12.99, 78.23);
	let h = fract(sin(vec4f(dot(c, k), dot(c + vec2f(1.0, 0.0), k), dot(c + vec2f(0.0, 1.0), k), dot(c + vec2f(1.0, 1.0), k))) * 437.58);
	return mix(mix(h.x, h.y, f.x), mix(h.z, h.w, f.x), f.y);
}

// 0 in the middle of a stripe, 1 between two; 0.5 where they are too fine to see.
fn stripes(x : f32) -> f32 {
	return mix(abs(fract(x) - 0.5) * 2.0, 0.5, smoothstep(0.25, 0.7, fwidth(x)));
}

// A conifer's bough: the picture is small and shows the bough as one smooth sheet. Twigs to both sides of it (it runs from
// the picture's lower left to its upper right) with needles; towards the edge of the sheet only they are left.
// x: > 0 something there, y: light or dark, z: how near the edge.
fn bough(uv : vec2f) -> vec3f {
	let p = vec2f(uv.x + 1.0 - uv.y, uv.x - 1.0 + uv.y) * 0.707;
	let bent = noise(uv * 6.0) + 0.5 * noise(uv * 17.0) - 0.75;
	let side = abs(p.y);
	let twig = stripes((p.x - side * 0.9 + bent * 0.20) * 10.0 + select(0.0, 0.4, p.y < 0.0));
	let needle = stripes((p.x + side * (0.7 + bent * 0.4) + bent * 0.05) * 60.0);
	let sheet = textureSampleLevel(leaves, leaves_sampler, uv, max(log2(f32(textureDimensions(leaves, 0).x)) - 4.0, 0.0)).a;
	let inside = smoothstep(0.35, 0.95, sheet);
	let clumps = noise(uv * 13.0 + 5.0) * 0.6 + noise(uv * 37.0) * 0.4;
	let cut = twig * 0.45 + needle * 0.40 + (clumps - 0.5) * 0.9;
	return vec3f(mix(0.08, 0.86, inside) - cut, clamp(1.15 - 0.35 * twig - 0.25 * needle - 0.55 * clumps, 0.0, 1.0), 1.0 - inside);
}

// Which mip the texture unit takes, about (it is asked for up to 16 samples along the longer side).
fn mip_at(uv : vec2f) -> f32 {
	let size = vec2f(textureDimensions(leaves, 0));
	let x = length(dpdx(uv) * size);
	let y = length(dpdy(uv) * size);
	return clamp(log2(max(max(min(x, y), max(x, y) / 16.0), 1e-6)), 0.0, 6.99);
}

fn leaf(in : Out) -> Marked {
	let lod = mip_at(in.uv);
	let level = u32(lod);
	var boost = mix(tree.cover[level >> 2u][level & 3u], tree.cover[(level + 1u) >> 2u][(level + 1u) & 3u], fract(lod));
	let texel = textureSample(leaves, leaves_sampler, in.uv);
	// A card seen on edge is only streaks.
	var card = cross(dpdx(in.point), dpdy(in.point));
	let card_length = length(card);
	let to_eye = normalize(in.to_eye);
	card = select(to_eye, card / max(card_length, 1e-20), card_length > 1e-12);
	boost *= smoothstep(0.02, 0.22, abs(dot(card, to_eye)));
	let conifer = tree.screen.w > 0.5;
	var needles = vec3f(1.0);
	if (conifer) {				// (the same for all pixels: derivatives are allowed)
		needles = bough(in.uv);
	}
	// With several samples per pixel the alpha becomes the covered part of the pixel.
	let alpha = texel.a * boost - tree.ambient.w;
	let alpha_step = max(fwidth(alpha), 1.0 / 255.0);
	let needle_step = max(fwidth(needles.x), 1.0 / 255.0);
	let several = tree.motion.z > 0.5;
	let covered = select(select(0.0, 1.0, alpha >= 0.0 && needles.x >= 0.0),
		clamp(alpha / alpha_step + 0.5, 0.0, 1.0) * clamp(needles.x / needle_step + 0.5, 0.0, 1.0), several);
	if (covered <= 0.0) {
		discard;
	}
	var picture = texel.rgb;
	if (conifer) {
		// Snow lies on the boughs and hangs at their rims; from below they are darker and green.
		let snow = tree.screen.w < 1.5;
		let above = smoothstep(-0.15, 0.25, dot(select(card, -card, card.z < 0.0), to_eye));
		let wood = luma(picture) * select(vec3f(0.60, 0.72, 0.48), vec3f(0.64, 0.72, 0.64), snow);
		let top = select(picture * 1.2, mix(wood, picture * 1.2 + 0.06, smoothstep(0.15, 0.55, needles.y)), snow);
		let below = mix(wood, picture * 1.05, 0.25 + 0.75 * needles.z * smoothstep(0.2, 0.6, needles.y));
		picture = mix(below, top, above) * (0.60 + 0.60 * needles.y);
	}
	var color = picture * in.light.rgb;
	var share = 0.0;
	if (tree.sun.w > 0.5) {
		// Round as the crown is, with some of the single branch in it.
		var n = normalize(in.normal);
		n = normalize(n + card * select(0.55, -0.55, dot(card, n) < 0.0));
		let facing = dot(n, tree.sun.xyz);
		var lit = max((facing + 0.3) / 1.3, 0.0) * mix(0.45, 1.0, in.light.w);
		lit = select(lit, mix(lit, 0.45 * in.light.w, 0.35), conifer);		// light goes round and through the needles
		// Through the leaf (not the wood): stronger colour, strongest with the sun behind it.
		let green = smoothstep(0.02, 0.13, picture.g - 0.5 * (picture.r + picture.b));
		let behind = max(dot(to_eye, -tree.sun.xyz), 0.0);
		let through = (0.22 * max(-facing, 0.0) + 0.55 * behind * behind * behind) * green * tree.sun_color.w;
		let glow = max(mix(vec3f(luma(picture)), picture, 1.35), vec3f(0.0)) * vec3f(1.10, 1.20, 0.70);
		let sunlight = (picture * lit + glow * through) * tree.sun_color.rgb * tree.tint.rgb;
		color += sunlight;
		share = luma(sunlight) / max(luma(color), 1e-4);
	}
	return Marked(vec4f(mix(tree.fog_color.rgb, clamp(color, vec3f(0.0), vec3f(1.0)), in.clear), covered),
		vec4f(clamp(share * tree.screen.z, 0.0, 1.0) * in.clear, in.clear, 0.75, 0.0));
}

@fragment fn fragment_main(in : Out) -> @location(0) vec4f { return leaf(in).color; }

@fragment fn fragment_marked(in : Out) -> Marked { return leaf(in); }
)wgsl";

} // namespace wgrhi
