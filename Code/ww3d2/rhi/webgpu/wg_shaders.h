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
** WGSL shaders of the WebGPU backend.
**
** ffp: the Direct3D 9 fixed-function pipeline, the same rules as the Vulkan backend's
** shaders/ffp_vert_body.glsl and ffp.frag without their later additions (generated normal maps, water, rocks, ...).
** 'Draw' must match wgrhi::DrawConstants in wg_draw.cpp.
**
** Matrices are uploaded in D3D memory order (row-major, row vectors). Read as WGSL column-major matrices,
** D3D's "v * M" becomes "M * v".
*/

namespace wgrhi {

static const char FfpShader[] = R"wgsl(
struct Light {
	diffuse : vec4f,
	specular : vec4f,
	ambient : vec4f,
	position : vec4f,		// camera space xyz, w = D3DLIGHTTYPE (1 point, 2 spot, 3 directional)
	direction : vec4f,		// camera space xyz (normalised), w = range
	attenuation : vec4f,	// a0, a1, a2, falloff
	spot : vec4f,			// cos(theta / 2), cos(phi / 2)
}

struct Draw {
	world_view : mat4x4f,
	proj : mat4x4f,
	normal_matrix : mat4x4f,	// inverse transpose of world_view (upper 3x3)
	tex_matrix : array<mat4x4f, 2>,
	mat_diffuse : vec4f,
	mat_ambient : vec4f,
	mat_specular : vec4f,
	mat_emissive : vec4f,
	global_ambient : vec4f,
	fog_params : vec4f,		// start, end, density
	fog_color : vec4f,
	tfactor : vec4f,
	misc : vec4f,			// specular power, alpha ref (0..255), pixel offset x, y (NDC)
	bump_matrix : array<vec4f, 2>,
	bump_luminance : array<vec4f, 2>,	// scale, offset
	vs_flags : vec4i,		// VS_* bits, fog mode, light count
	mat_sources : vec4i,	// ambient, diffuse, specular, emissive (D3DMCS_*)
	tex_gen : array<vec4i, 2>,		// coordinate index, TCI mode, transform flags (D3DTTFF_*), input component count
	stage_color : array<vec4i, 2>,	// op, arg1, arg2, arg0
	stage_alpha : array<vec4i, 2>,
	stage_misc : array<vec4i, 2>,	// result arg, texture bound, border addressing (1 u, 2 v)
	ps_flags : vec4i,		// alpha func (0 = test off), fog on, specular add
	lights : array<Light, 4>,
	border_color : array<vec4f, 2>,
	sampler_misc : vec4f,	// mip level bias of both stages
	soft : vec4f,			// distance over which particles fade (m), kind: 1 fades by alpha, 2 by colour; water: 3 surface, 4 layer that adds to it, 5 see-through surface; 1: a pool, still; or 6 the sun's disc, what clouds leave of it; w: what it is made of (Surface_Mark)
	mark : vec4f,			// for SceneMarks: the sun among the lights (-1: none), kind of surface, share of the sun if prelit, occlusion
}

@group(0) @binding(0) var<uniform> d : Draw;
@group(1) @binding(0) var tex0 : texture_2d<f32>;
@group(1) @binding(1) var tex1 : texture_2d<f32>;
@group(1) @binding(2) var samp0 : sampler;
@group(1) @binding(3) var samp1 : sampler;
@group(2) @binding(0) var scene_depth : texture_2d<f32>;		// fragment_soft and fragment_water only

const VS_LIGHTING = 1;
const VS_NORMALIZE = 2;
const VS_LOCAL_VIEWER = 4;
const VS_SPECULAR = 8;
const VS_COLOR_VERTEX = 16;
const VS_RANGE_FOG = 32;
const VS_HAS_NORMAL = 64;
const VS_HAS_DIFFUSE = 128;
const VS_HAS_SPECULAR = 256;
const VS_FOG = 512;

struct VertexIn {
	@location(0) position : vec3f,
	@location(1) normal : vec3f,
	@location(2) diffuse_bgra : vec4f,		// D3DCOLOR
	@location(3) specular_bgra : vec4f,
	@location(4) t0 : vec4f,				// missing components read as (0, 0, 0, 1)
	@location(5) t1 : vec4f,
	@location(6) t2 : vec4f,
	@location(7) t3 : vec4f,
}

struct VertexOut {
	@invariant @builtin(position) position : vec4f,		// several passes over one mesh must hit the same depth
	@location(0) diffuse : vec4f,
	@location(1) specular : vec4f,
	@location(2) tex0 : vec4f,
	@location(3) tex1 : vec4f,
	@location(4) view_position : vec3f,		// fog is evaluated per pixel
	@location(5) sun : f32,					// part of the diffuse colour that comes from the sun
}

fn vs(flag : i32) -> bool { return (d.vs_flags.x & flag) != 0; }

fn material_colour(source : i32, material : vec4f, diffuse : vec4f, specular : vec4f) -> vec4f {
	if (vs(VS_COLOR_VERTEX)) {
		if (source == 1 && vs(VS_HAS_DIFFUSE)) { return diffuse; }
		if (source == 2 && vs(VS_HAS_SPECULAR)) { return specular; }
	}
	return material;
}

fn texture_coords(stage : i32, input : array<vec4f, 4>, position : vec3f, normal : vec3f) -> vec4f {
	let gen = d.tex_gen[stage];
	var sets = input;
	var coords : vec4f;
	if (gen.y == 1) {			// D3DTSS_TCI_CAMERASPACENORMAL
		coords = vec4f(normal, 1.0);
	} else if (gen.y == 2) {	// D3DTSS_TCI_CAMERASPACEPOSITION
		coords = vec4f(position, 1.0);
	} else if (gen.y == 3) {	// D3DTSS_TCI_CAMERASPACEREFLECTIONVECTOR
		coords = vec4f(reflect(normalize(position), normal), 1.0);
	} else if (gen.y == 4) {	// D3DTSS_TCI_SPHEREMAP
		let r = reflect(normalize(position), normal);
		let m = 2.0 * sqrt(r.x * r.x + r.y * r.y + (r.z + 1.0) * (r.z + 1.0));
		coords = vec4f(r.x / m + 0.5, r.y / m + 0.5, 0.0, 1.0);
	} else {
		// D3D pads coordinates so that 2D ones pick up the translation in the third matrix row.
		let t = sets[clamp(gen.x, 0, 3)];
		if (gen.w == 1) { coords = vec4f(t.x, 1.0, 0.0, 0.0); }
		else if (gen.w == 2) { coords = vec4f(t.xy, 1.0, 0.0); }
		else if (gen.w == 3) { coords = vec4f(t.xyz, 1.0); }
		else { coords = t; }
	}
	if ((gen.z & 0xFF) != 0) {	// D3DTTFF_COUNTn: apply the texture matrix
		coords = d.tex_matrix[stage] * coords;
	}
	return coords;
}

fn transformed(in : VertexIn) -> VertexOut {
	let in_diffuse = in.diffuse_bgra.bgra;
	let in_specular = in.specular_bgra.bgra;
	let view_position = d.world_view * vec4f(in.position, 1.0);
	let position = view_position.xyz;
	var normal = vec3f(0.0);
	if (vs(VS_HAS_NORMAL)) {
		normal = (d.normal_matrix * vec4f(in.normal, 0.0)).xyz;
		if (vs(VS_NORMALIZE)) {
			normal = normalize(normal);
		}
	}

	var out : VertexOut;
	if (vs(VS_LIGHTING)) {
		let m_ambient = material_colour(d.mat_sources.x, d.mat_ambient, in_diffuse, in_specular);
		let m_diffuse = material_colour(d.mat_sources.y, d.mat_diffuse, in_diffuse, in_specular);
		let m_specular = material_colour(d.mat_sources.z, d.mat_specular, in_diffuse, in_specular);
		let m_emissive = material_colour(d.mat_sources.w, d.mat_emissive, in_diffuse, in_specular);
		var ambient_sum = vec3f(0.0);
		var diffuse_sum = vec3f(0.0);
		var specular_sum = vec3f(0.0);
		var sun_sum = vec3f(0.0);
		let n = normal / max(length(normal), 1e-10);
		var to_viewer = vec3f(0.0, 0.0, -1.0);
		if (vs(VS_LOCAL_VIEWER)) {
			to_viewer = normalize(-position);
		}
		for (var i = 0; i < d.vs_flags.z; i++) {
			let light = d.lights[i];
			var l : vec3f;
			var attenuation = 1.0;
			let kind = i32(light.position.w);
			if (kind == 3) {
				l = -light.direction.xyz;
			} else {
				let delta = light.position.xyz - position;
				let dist = length(delta);
				if (dist > light.direction.w) {
					continue;
				}
				l = delta / max(dist, 1e-6);
				attenuation = 1.0 / max(light.attenuation.x + light.attenuation.y * dist + light.attenuation.z * dist * dist, 1e-6);
				if (kind == 2) {
					let rho = dot(-l, light.direction.xyz);
					if (rho <= light.spot.y) {
						attenuation = 0.0;
					} else if (rho <= light.spot.x) {
						attenuation *= pow((rho - light.spot.y) / max(light.spot.x - light.spot.y, 1e-6), light.attenuation.w);
					}
				}
			}
			let n_dot_l = max(dot(n, l), 0.0);
			ambient_sum += attenuation * light.ambient.rgb;
			diffuse_sum += attenuation * n_dot_l * light.diffuse.rgb;
			if (i == i32(d.mark.x)) {
				sun_sum = attenuation * n_dot_l * light.diffuse.rgb;
			}
			if (vs(VS_SPECULAR) && n_dot_l > 0.0) {
				let h = normalize(l + to_viewer);
				specular_sum += attenuation * pow(max(dot(n, h), 1e-10), d.misc.x) * light.specular.rgb;
			}
		}
		out.diffuse = clamp(vec4f(m_emissive.rgb + m_ambient.rgb * (d.global_ambient.rgb + ambient_sum) + m_diffuse.rgb * diffuse_sum, m_diffuse.a), vec4f(0.0), vec4f(1.0));
		out.specular = clamp(vec4f(m_specular.rgb * specular_sum, 0.0), vec4f(0.0), vec4f(1.0));
		let luma = vec3f(0.299, 0.587, 0.114);
		let shaded = clamp(m_emissive.rgb + m_ambient.rgb * (d.global_ambient.rgb + ambient_sum) + m_diffuse.rgb * (diffuse_sum - sun_sum), vec3f(0.0), vec3f(1.0));
		out.sun = 1.0 - dot(shaded, luma) / max(dot(out.diffuse.rgb, luma), 1e-4);
	} else {
		out.diffuse = select(vec4f(1.0), in_diffuse, vs(VS_HAS_DIFFUSE));
		out.specular = select(vec4f(0.0), in_specular, vs(VS_HAS_SPECULAR));
	}
	let sets = array<vec4f, 4>(in.t0, in.t1, in.t2, in.t3);
	out.tex0 = texture_coords(0, sets, position, normal);
	out.tex1 = texture_coords(1, sets, position, normal);
	out.view_position = position;
	var clip = d.proj * view_position;
	// D3D9 samples at integer pixel coordinates, WebGPU at pixel centres: shift by half a pixel.
	clip = vec4f(clip.xy + d.misc.zw * clip.w, clip.zw);
	out.position = clip;
	return out;
}

@vertex fn vertex_main(in : VertexIn) -> VertexOut { return transformed(in); }

// Pixel stage: the texture stages' colour and alpha operations, specular add, fog and alpha test.

struct Pixel {
	diffuse : vec4f,
	specular : vec4f,
	current : vec4f,
	temp : vec4f,
	texel : vec4f,
}

fn argument(p : Pixel, arg : i32) -> vec4f {
	var v : vec4f;
	switch (arg & 0xF) {		// D3DTA_*
		case 0: { v = p.diffuse; }
		case 1: { v = p.current; }
		case 2: { v = p.texel; }
		case 3: { v = d.tfactor; }
		case 4: { v = p.specular; }
		case 5: { v = p.temp; }
		default: { v = vec4f(1.0); }
	}
	if ((arg & 0x10) != 0) { v = 1.0 - v; }				// D3DTA_COMPLEMENT
	if ((arg & 0x20) != 0) { v = vec4f(v.a); }			// D3DTA_ALPHAREPLICATE
	return v;
}

fn operation(p : Pixel, op : i32, a1 : vec4f, a2 : vec4f, a0 : vec4f) -> vec4f {	// D3DTOP_*
	switch (op) {
		case 3: { return a2; }
		case 4: { return a1 * a2; }
		case 5: { return a1 * a2 * 2.0; }
		case 6: { return a1 * a2 * 4.0; }
		case 7: { return a1 + a2; }
		case 8: { return a1 + a2 - 0.5; }
		case 9: { return (a1 + a2 - 0.5) * 2.0; }
		case 10: { return a1 - a2; }
		case 11: { return a1 + a2 - a1 * a2; }
		case 12: { return mix(a2, a1, p.diffuse.a); }
		case 13: { return mix(a2, a1, p.texel.a); }
		case 14: { return mix(a2, a1, d.tfactor.a); }
		case 15: { return a1 + a2 * (1.0 - p.texel.a); }
		case 16: { return mix(a2, a1, p.current.a); }
		case 18: { return vec4f(a1.rgb + a1.a * a2.rgb, a1.a); }
		case 19: { return vec4f(a1.rgb * a2.rgb + a1.a, a1.a); }
		case 20: { return vec4f(a1.rgb + (1.0 - a1.a) * a2.rgb, a1.a); }
		case 21: { return vec4f((1.0 - a1.rgb) * a2.rgb + a1.a, a1.a); }
		case 24: { return vec4f(clamp(dot(a1.rgb - 0.5, a2.rgb - 0.5) * 4.0, 0.0, 1.0)); }
		case 25: { return a0 + a1 * a2; }
		case 26: { return mix(a2, a1, a0); }
		default: { return a1; }
	}
}

fn projected(coords : vec4f, flags : i32) -> vec2f {
	if ((flags & 256) != 0) {	// D3DTTFF_PROJECTED: divide by the last used component
		let count = flags & 0xFF;
		return coords.xy / select(select(coords.y, coords.z, count == 3), coords.w, count == 4);
	}
	return coords.xy;
}

// WebGPU has no border addressing: samplers clamp, and the border colour is put in here.
fn with_border(stage : i32, texel : vec4f, uv : vec2f) -> vec4f {
	let border = d.stage_misc[stage].z;
	if (((border & 1) != 0 && (uv.x < 0.0 || uv.x > 1.0)) || ((border & 2) != 0 && (uv.y < 0.0 || uv.y > 1.0))) {
		return d.border_color[stage];
	}
	return texel;
}

fn stage_result(p : Pixel, stage : i32) -> Pixel {
	var q = p;
	let color = d.stage_color[stage];
	let alpha = d.stage_alpha[stage];
	let c = operation(p, color.x, argument(p, color.y), argument(p, color.z), argument(p, color.w));
	var a = p.current.a;
	if (color.x == 24) {
		a = c.a;
	} else if (alpha.x > 1) {
		a = operation(p, alpha.x, argument(p, alpha.y), argument(p, alpha.z), argument(p, alpha.w)).a;
	}
	let result = clamp(vec4f(c.rgb, a), vec4f(0.0), vec4f(1.0));
	if (d.stage_misc[stage].x == 5) {
		q.temp = result;
	} else {
		q.current = result;
	}
	return q;
}

fn fog_factor(view_position : vec3f) -> f32 {
	if (!vs(VS_FOG)) {
		return 1.0;
	}
	let dist = select(abs(view_position.z), length(view_position), vs(VS_RANGE_FOG));
	var fog = 1.0;
	if (d.vs_flags.y == 3) {			// D3DFOG_LINEAR
		fog = (d.fog_params.y - dist) / max(d.fog_params.y - d.fog_params.x, 1e-6);
	} else if (d.vs_flags.y == 1) {		// D3DFOG_EXP
		fog = exp(-d.fog_params.z * dist);
	} else if (d.vs_flags.y == 2) {		// D3DFOG_EXP2
		fog = exp(-(d.fog_params.z * dist) * (d.fog_params.z * dist));
	}
	return clamp(fog, 0.0, 1.0);
}

fn alpha_test(alpha : f32) -> bool {
	let a = floor(alpha * 255.0 + 0.5);
	let r = d.misc.y;
	switch (d.ps_flags.x) {			// D3DCMP_*
		case 1: { return false; }
		case 2: { return a < r; }
		case 3: { return a == r; }
		case 4: { return a <= r; }
		case 5: { return a > r; }
		case 6: { return a != r; }
		case 7: { return a >= r; }
		default: { return true; }
	}
}

fn shade(in : VertexOut) -> vec4f {
	let op0 = d.stage_color[0].x;
	let op1 = d.stage_color[1].x;

	// Both textures are always sampled: WGSL wants that outside of branches.
	let uv0 = projected(in.tex0, d.tex_gen[0].z);
	var texel0 = textureSampleBias(tex0, samp0, uv0, d.sampler_misc.x);
	texel0 = select(vec4f(0.0, 0.0, 0.0, 1.0), with_border(0, texel0, uv0), d.stage_misc[0].y != 0);

	// BUMPENVMAP (22), BUMPENVMAPLUMINANCE (23): the texture shifts the next stage's coordinates.
	let bump = op0 == 22 || op0 == 23;
	let m = d.bump_matrix[0];
	let shift = select(vec2f(0.0), vec2f(m.x * texel0.x + m.z * texel0.y, m.y * texel0.x + m.w * texel0.y), bump);
	let luminance = select(1.0, clamp(texel0.z * d.bump_luminance[0].x + d.bump_luminance[0].y, 0.0, 1.0), op0 == 23);

	let uv1 = projected(in.tex1, d.tex_gen[1].z) + shift;
	var texel1 = textureSampleBias(tex1, samp1, uv1, d.sampler_misc.y);
	texel1 = select(vec4f(0.0, 0.0, 0.0, 1.0), with_border(1, texel1, uv1), d.stage_misc[1].y != 0);

	var p : Pixel;
	p.diffuse = in.diffuse;
	p.specular = in.specular;
	p.current = in.diffuse;
	p.temp = vec4f(0.0);
	if (op0 > 1) {			// D3DTOP_DISABLE ends the cascade
		if (!bump) {
			p.texel = texel0;
			p = stage_result(p, 0);
		}
		if (op1 > 1 && op1 != 22 && op1 != 23) {
			p.texel = texel1;
			p = stage_result(p, 1);
		}
	}

	var color = vec4f(p.current.rgb * luminance, p.current.a);
	if (d.ps_flags.z != 0) {
		color = vec4f(clamp(color.rgb + in.specular.rgb, vec3f(0.0), vec3f(1.0)), color.a);
	}
	if (d.soft.y > 5.5) {			// the sun behind clouds
		color = vec4f(color.rgb * d.soft.z, color.a);
	}
	if (d.ps_flags.y != 0) {
		color = vec4f(mix(d.fog_color.rgb, color.rgb, fog_factor(in.view_position)), color.a);
	}
	let alpha_step = max(fwidth(color.a), 1.0 / 255.0);
	if (!alpha_test(color.a)) {
		if (d.ps_flags.w == 0) {
			discard;
		}
	}
	if (d.ps_flags.w != 0) {		// the alpha becomes the covered part of the pixel
		let border = (d.misc.y + select(-0.5, 0.5, d.ps_flags.x == 5)) / 255.0;
		color.a = clamp((color.a - border) / alpha_step + 0.5, 0.0, 1.0);
	}
	return color;
}

@fragment fn fragment_main(in : VertexOut) -> @location(0) vec4f { return shade(in); }

// Particles fade out where they come close to the opaque world behind them (wg_particles.cpp).
@fragment fn fragment_soft(in : VertexOut) -> @location(0) vec4f {
	let color = shade(in);
	let sign_z = d.proj[2][3];		// which way the camera looks: 1 or -1
	// D3D projection: depth = _33 * _34 + _43 / distance; it stays below its first part, which is just above 1.
	let behind = d.proj[3][2] / min(textureLoad(scene_depth, vec2i(in.position.xy), 0).x - d.proj[2][2] * sign_z, -1e-6);
	let fade = clamp((behind - in.view_position.z * sign_z) / d.soft.x, 0.0, 1.0);
	return select(vec4f(color.rgb, color.a * fade), vec4f(color.rgb * fade, color.a), d.soft.y > 1.5);
}

// The opaque world with shadows or occlusion on: also notes what they may take away (wg_shadow_shaders.h).
struct Marked { @location(0) color : vec4f, @location(1) mark : vec4f }

@fragment fn fragment_marked(in : VertexOut) -> Marked {
	let through_fog = select(1.0, fog_factor(in.view_position), d.ps_flags.y != 0);
	let sun = select(clamp(in.sun, 0.0, 1.0), d.mark.z, d.mark.y < 0.75);
	return Marked(shade(in), vec4f(sun * through_fog, d.mark.w * through_fog, d.mark.y, d.soft.w));
}
)wgsl";

// Clears a part of the target (whole ones are cleared when their pass begins).
static const char ClearShader[] = R"wgsl(
struct Clear { color : vec4f, depth : vec4f }
@group(0) @binding(0) var<uniform> c : Clear;

@vertex fn vertex_main(@builtin(vertex_index) i : u32) -> @builtin(position) vec4f {
	return vec4f(f32((i << 1u) & 2u) * 2.0 - 1.0, f32(i & 2u) * 2.0 - 1.0, c.depth.x, 1.0);
}

@fragment fn fragment_main() -> @location(0) vec4f { return c.color; }
)wgsl";

// The back buffer onto the page's canvas, through the game's gamma ramp; also scaled copies between render targets.
static const char BlitShader[] = R"wgsl(
struct Blit {
	rect : vec4f,					// source: u0, v0, width, height
	flags : vec4f,					// x: 1 = apply the ramp, opaque
	ramp : array<vec4f, 64>,
}
@group(0) @binding(0) var<uniform> b : Blit;
@group(1) @binding(0) var source : texture_2d<f32>;
@group(1) @binding(1) var unused : texture_2d<f32>;
@group(1) @binding(2) var samp : sampler;

struct Out { @builtin(position) position : vec4f, @location(0) uv : vec2f }

@vertex fn vertex_main(@builtin(vertex_index) i : u32) -> Out {
	let corner = vec2f(f32((i << 1u) & 2u), f32(i & 2u));
	var out : Out;
	out.position = vec4f(corner.x * 2.0 - 1.0, 1.0 - corner.y * 2.0, 0.0, 1.0);
	out.uv = b.rect.xy + corner * b.rect.zw;
	return out;
}

fn ramped(x : f32, channel : i32) -> f32 {
	let f = clamp(x, 0.0, 1.0) * 63.0;
	let i = min(i32(f), 62);
	return mix(b.ramp[i][channel], b.ramp[i + 1][channel], f - f32(i));
}

@fragment fn fragment_main(in : Out) -> @location(0) vec4f {
	let c = textureSampleLevel(source, samp, in.uv, 0.0);
	if (b.flags.x == 0.0) {
		return c;
	}
	return vec4f(ramped(c.r, 0), ramped(c.g, 1), ramped(c.b, 2), 1.0);
}
)wgsl";

} // namespace wgrhi
