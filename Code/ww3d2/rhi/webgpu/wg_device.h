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
** WebGPU RHI backend (web port): the D3D9-style device of rhi.h on top of the browser's WebGPU.
**
** Model (same as the Vulkan backend where possible):
**  - Every resource keeps its contents in CPU memory in its D3D9 format, so Lock/Unlock and the D3DX-style
**    helpers behave exactly like D3D9. GPU copies are made when a resource is used for drawing.
**  - Render targets and depth buffers exist on the GPU only. WebGPU can't be waited for, so they can't be read back.
**  - Commands are recorded into one encoder. Queue writes happen before everything recorded, so a resource that
**    changes after a recorded draw used it forces a Flush first (Mark_Used / Before_Change).
**  - Per-draw data (constants, dynamic vertices and indices) is collected in CPU memory (Ring) and written to the
**    GPU just before submitting.
*/

#include "../rhi.h"
#include "../rhi_format.h"

#include <webgpu/webgpu.h>

#include <array>
#include <atomic>
#include <cstdint>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace wgrhi {

using namespace rhishared;

class Device;
class Texture;

void Log(const char *format, ...);

// The browser's device, asked for by the page before the game starts (Commando/web/shell.html); null without WebGPU.
WGPUDevice Get_Browser_Device(void);
// Size of the page's canvas in screen pixels: the "monitor" of this backend.
void Get_Canvas_Size(unsigned &width, unsigned &height);

struct GpuImage
{
	WGPUTexture Texture = nullptr;
	WGPUTextureView View = nullptr;				// all levels
	WGPUTextureView AttachmentView = nullptr;	// level 0
	WGPUTextureFormat Format = WGPUTextureFormat_Undefined;
	unsigned Width = 0;
	unsigned Height = 0;
	unsigned Levels = 0;
	unsigned Samples = 1;
	uint32_t Id = 0;		// never reused (key of cached bind groups)
	uint64_t UsedIn = 0;	// submission whose recorded commands use it
};

/*
** Surface: a standalone surface or one mip level of a Texture. Level surfaces share the texture's reference
** count, like in D3D9.
*/
class Surface final : public RhiSurface
{
public:
	Surface(Device *device, const D3DSURFACE_DESC &desc, bool gpu_only, bool owned_by_device = false);
	Surface(Texture *parent, UINT level, const D3DSURFACE_DESC &desc);

	ULONG AddRef(void) override;
	ULONG Release(void) override;

	HRESULT GetDesc(D3DSURFACE_DESC *desc) override { *desc = Desc; return D3D_OK; }
	HRESULT LockRect(D3DLOCKED_RECT *locked, const RECT *rect, DWORD flags) override;
	HRESULT UnlockRect(void) override;

	bool Get_Cpu_Image(CpuImage &out);		// false for GPU-only surfaces
	GpuImage *Get_Gpu_Image(void);			// null for surfaces in CPU memory
	void Mark_Cpu_Dirty(void);
	void Resize_Gpu(const D3DSURFACE_DESC &desc);

	D3DSURFACE_DESC Desc;

private:
	friend class Texture;
	~Surface();

	Device *Dev;
	Texture *Parent = nullptr;
	UINT Level = 0;
	std::atomic<ULONG> Refs{1};
	std::vector<uint8_t> Cpu;
	unsigned Pitch = 0;
	GpuImage Gpu;
	bool GpuOnly = false;
	bool OwnedByDevice = false;		// back buffer, depth: no device reference (avoids a cycle)
};

class Texture final : public RhiTexture
{
public:
	Texture(Device *device, UINT width, UINT height, UINT levels, DWORD usage, D3DFORMAT format, D3DPOOL pool);

	ULONG AddRef(void) override { return ++Refs; }
	ULONG Release(void) override;

	D3DRESOURCETYPE GetType(void) override { return D3DRTYPE_TEXTURE; }
	DWORD GetLevelCount(void) override { return Levels; }
	DWORD SetLOD(DWORD lod) override { DWORD old = LOD; LOD = lod; return old; }
	DWORD GetLOD(void) override { return LOD; }
	DWORD SetPriority(DWORD priority) override { DWORD old = Priority; Priority = priority; return old; }
	DWORD GetPriority(void) override { return Priority; }

	HRESULT GetLevelDesc(UINT level, D3DSURFACE_DESC *desc) override;
	HRESULT GetSurfaceLevel(UINT level, RhiSurface **surface) override;
	HRESULT LockRect(UINT level, D3DLOCKED_RECT *locked, const RECT *rect, DWORD flags) override;
	HRESULT UnlockRect(UINT level) override;

	bool Is_Render_Target(void) const { return (Usage & D3DUSAGE_RENDERTARGET) != 0; }
	bool Get_Level_Image(UINT level, CpuImage &out);
	void Mark_Dirty(void) { Dirty = true; }
	// Hands a loaded picture to the graphics card and frees the copy in the engine's memory, which is scarce in the
	// browser and would not hold high resolution textures. Only big compressed ones: nothing reads or changes those later.
	void Drop_Cpu_Copy(void);
	// Brings the GPU copy up to date and returns it; null if there is none.
	GpuImage *Prepare_For_Sampling(void);

	D3DFORMAT Format;
	UINT Width;
	UINT Height;
	UINT Levels;
	DWORD Usage;
	D3DPOOL Pool;
	GpuImage Gpu;
	bool Water = false;		// a water surface
	int Shine = 0;			// 1 metal, 2 polished, 3 glass (Surface_Of_Name)
	bool WaterMirror = false;	// its painted reflection
	int Sky = 0;			// 1 a layer of clouds, 2 the sun's disc
	int Tree = 0;			// leaves: 1 + their kind, -1 a trunk (wg_trees.cpp)
	std::string Name;		// the file's, in small letters
	bool Halo = false;		// a glow that sits on its lamp, not a particle

private:
	~Texture();
	void Allocate_Cpu_Levels(void);

	Device *Dev;
	std::atomic<ULONG> Refs{1};
	std::vector<std::vector<uint8_t>> CpuLevels;
	int OpenLocks = 0;
	bool Dropped = false;		// CpuLevels is empty, see Drop_Cpu_Copy
	std::vector<Surface *> LevelSurfaces;
	bool Dirty = true;
	DWORD LOD = 0;
	DWORD Priority = 0;
};

/*
** Contents of a vertex or index buffer. Buffers that rarely change get a GPU buffer of their own; from the others
** each draw copies the part it needs.
*/
class Buffer
{
public:
	Buffer(Device *device, UINT length, DWORD usage);
	~Buffer();
	HRESULT Lock(UINT offset, UINT size, void **data);
	WGPUBuffer Get_Static(WGPUBufferUsage usage);	// null: copy the part

	uint32_t Get_Version(void) const { return uint32_t(Version); }

	std::vector<uint8_t> Data;
	const uint32_t Id;		// never reused

private:
	Device *Dev;
	bool Streamed;
	unsigned Changes = 0;
	uint64_t Version = 0;
	uint64_t GpuVersion = 0;
	uint64_t UsedIn = 0;
	WGPUBuffer Gpu = nullptr;
};

class VertexBuffer final : public RhiVertexBuffer
{
public:
	VertexBuffer(Device *device, UINT length, DWORD usage, DWORD fvf, D3DPOOL pool) : Storage(device, length, usage) { Desc = { D3DFMT_VERTEXDATA, D3DRTYPE_VERTEXBUFFER, usage, pool, length, fvf }; }
	ULONG AddRef(void) override { return ++Refs; }
	ULONG Release(void) override { const ULONG r = --Refs; if (r == 0) delete this; return r; }
	HRESULT Lock(UINT offset, UINT size, void **data, DWORD) override { return Storage.Lock(offset, size, data); }
	HRESULT Unlock(void) override { return D3D_OK; }
	HRESULT GetDesc(D3DVERTEXBUFFER_DESC *desc) override { *desc = Desc; return D3D_OK; }
	Buffer Storage;
	D3DVERTEXBUFFER_DESC Desc;
private:
	~VertexBuffer() override = default;
	std::atomic<ULONG> Refs{1};
};

class IndexBuffer final : public RhiIndexBuffer
{
public:
	IndexBuffer(Device *device, UINT length, DWORD usage, D3DFORMAT format, D3DPOOL pool) : Storage(device, length, usage) { Desc = { format, D3DRTYPE_INDEXBUFFER, usage, pool, length }; }
	ULONG AddRef(void) override { return ++Refs; }
	ULONG Release(void) override { const ULONG r = --Refs; if (r == 0) delete this; return r; }
	HRESULT Lock(UINT offset, UINT size, void **data, DWORD) override { return Storage.Lock(offset, size, data); }
	HRESULT Unlock(void) override { return D3D_OK; }
	HRESULT GetDesc(D3DINDEXBUFFER_DESC *desc) override { *desc = Desc; return D3D_OK; }
	Buffer Storage;
	D3DINDEXBUFFER_DESC Desc;
private:
	~IndexBuffer() override = default;
	std::atomic<ULONG> Refs{1};
};

WGPUShaderModule Create_Module(WGPUDevice device, const char *code);

// Data of the draws recorded since the last submission.
struct Ring
{
	WGPUBuffer Gpu = nullptr;
	std::vector<uint8_t> Cpu;
	size_t Used = 0;
};

class Device final : public RhiDevice
{
public:
	Device(WGPUDevice device, D3DPRESENT_PARAMETERS *params, HRESULT *result);

	ULONG AddRef(void) override { return ++Refs; }
	ULONG Release(void) override;

	HRESULT TestCooperativeLevel(void) override { return D3D_OK; }
	HRESULT Reset(D3DPRESENT_PARAMETERS *params) override;
	HRESULT Present(const RECT *src, const RECT *dst, HWND dest_window, const RGNDATA *dirty) override;
	HRESULT BeginScene(void) override { return D3D_OK; }
	HRESULT EndScene(void) override { return D3D_OK; }
	HRESULT Clear(DWORD count, const D3DRECT *rects, DWORD flags, D3DCOLOR color, float z, DWORD stencil) override;
	HRESULT SetViewport(const D3DVIEWPORT9 *viewport) override { Viewport = *viewport; return D3D_OK; }
	void SetGammaRamp(UINT swap_chain, DWORD flags, const D3DGAMMARAMP *ramp) override;
	HRESULT GetDisplayMode(UINT swap_chain, D3DDISPLAYMODE *mode) override;
	HRESULT GetDeviceCaps(D3DCAPS9 *caps) override { *caps = Reference_Caps(); return D3D_OK; }
	UINT GetAvailableTextureMem(void) override { return 1024u * 1024u * 1024u; }	// the browser doesn't tell
	HRESULT EvictManagedResources(void) override { return D3D_OK; }
	HRESULT ValidateDevice(DWORD *num_passes) override { *num_passes = 1; return D3D_OK; }

	HRESULT CreateTexture(UINT width, UINT height, UINT levels, DWORD usage, D3DFORMAT format, D3DPOOL pool, RhiTexture **texture, HANDLE *shared_handle) override;
	HRESULT CreateVertexBuffer(UINT length, DWORD usage, DWORD fvf, D3DPOOL pool, RhiVertexBuffer **buffer, HANDLE *shared_handle) override;
	HRESULT CreateIndexBuffer(UINT length, DWORD usage, D3DFORMAT format, D3DPOOL pool, RhiIndexBuffer **buffer, HANDLE *shared_handle) override;
	HRESULT CreateRenderTarget(UINT width, UINT height, D3DFORMAT format, D3DMULTISAMPLE_TYPE multisample, DWORD quality, BOOL lockable, RhiSurface **surface, HANDLE *shared_handle) override;
	HRESULT CreateOffscreenPlainSurface(UINT width, UINT height, D3DFORMAT format, D3DPOOL pool, RhiSurface **surface, HANDLE *shared_handle) override;
	HRESULT CreateAdditionalSwapChain(D3DPRESENT_PARAMETERS *, RhiSwapChain **swap_chain) override { *swap_chain = nullptr; return D3DERR_NOTAVAILABLE; }

	HRESULT UpdateTexture(RhiBaseTexture *src, RhiBaseTexture *dst) override;
	HRESULT UpdateSurface(RhiSurface *src, const RECT *src_rect, RhiSurface *dst, const POINT *dst_point) override;
	HRESULT GetRenderTargetData(RhiSurface *render_target, RhiSurface *dst) override;
	HRESULT GetFrontBufferData(UINT swap_chain, RhiSurface *dst) override;
	HRESULT StretchRect(RhiSurface *src, const RECT *src_rect, RhiSurface *dst, const RECT *dst_rect, D3DTEXTUREFILTERTYPE filter) override;

	HRESULT GetBackBuffer(UINT swap_chain, UINT index, D3DBACKBUFFER_TYPE type, RhiSurface **surface) override;
	HRESULT GetRenderTarget(DWORD index, RhiSurface **surface) override;
	HRESULT SetRenderTarget(DWORD index, RhiSurface *surface) override;
	HRESULT GetDepthStencilSurface(RhiSurface **surface) override;
	HRESULT SetDepthStencilSurface(RhiSurface *surface) override;

	HRESULT SetTransform(D3DTRANSFORMSTATETYPE state, const D3DMATRIX *matrix) override;
	HRESULT GetTransform(D3DTRANSFORMSTATETYPE state, D3DMATRIX *matrix) override;
	HRESULT SetMaterial(const D3DMATERIAL9 *material) override { Material = *material; return D3D_OK; }
	HRESULT SetLight(DWORD index, const D3DLIGHT9 *light) override;
	HRESULT LightEnable(DWORD index, BOOL enable) override;
	HRESULT SetRenderState(D3DRENDERSTATETYPE state, DWORD value) override;
	HRESULT SetTextureStageState(DWORD stage, D3DTEXTURESTAGESTATETYPE type, DWORD value) override;
	HRESULT SetSamplerState(DWORD sampler, D3DSAMPLERSTATETYPE type, DWORD value) override;
	HRESULT SetTexture(DWORD stage, RhiBaseTexture *texture) override;
	HRESULT SetNPatchMode(float) override { return D3D_OK; }
	HRESULT SetSoftwareVertexProcessing(BOOL) override { return D3D_OK; }

	HRESULT SetFVF(DWORD fvf) override { FVF = fvf; return D3D_OK; }
	HRESULT SetVertexShader(void *) override { return D3D_OK; }
	HRESULT SetStreamSource(UINT stream, RhiVertexBuffer *buffer, UINT offset, UINT stride) override;
	HRESULT SetIndices(RhiIndexBuffer *buffer) override;
	HRESULT DrawIndexedPrimitive(D3DPRIMITIVETYPE type, INT base_vertex, UINT min_index, UINT num_vertices, UINT start_index, UINT prim_count) override;

	HRESULT LoadSurfaceFromSurface(RhiSurface *dst, const RECT *dst_rect, RhiSurface *src, const RECT *src_rect, DWORD filter, D3DCOLOR color_key) override;
	HRESULT SaveSurfaceToFile(const char *path, RhiImageFileFormat format, RhiSurface *surface) override;
	HRESULT CreateTextureChecked(UINT width, UINT height, UINT levels, DWORD usage, D3DFORMAT format, D3DPOOL pool, RhiTexture **texture) override;
	HRESULT CreateTextureFromFile(const char *, UINT, RhiTexture **texture) override { *texture = nullptr; return E_NOTIMPL; }
	HRESULT FilterTexture(RhiBaseTexture *texture, UINT src_level, DWORD filter) override;

	void SetRenderPhase(RhiRenderPhase phase) override;
	void SetWorldCamera(const D3DMATRIX &view, const D3DMATRIX &projection) override;
	void SetSunLight(const float *toward_sun) override;
	void SetSunColor(const float *rgb) override { SunColor[0] = rgb[0]; SunColor[1] = rgb[1]; SunColor[2] = rgb[2]; }
	void SetSceneLights(UINT count, const RhiLightSource *lights) override;
	void SetDynamicLights(UINT count, const RhiLightSource *lights) override;
	int WantsWeather(void) const override;
	void SetWeather(const RhiWeather &weather) override;
	float GetSunThroughClouds(const float *eye) const override;
	void SetDrawLighting(RhiDrawLighting lighting) override { DrawLighting = lighting; }
	void SetMotionObject(const void *key, const D3DMATRIX *) override { DrawObject = key; }
	void SetTraceMode(RhiTraceMode mode) override { TraceMode = mode; }
	bool HasRayTracedShadows(void) const override { return Rhi_Get_Enhancement(RhiEnhancement::SUN_SHADOWS); }	// shadow maps, but the engine's part is the same
	bool WantsShadowCastersFirst(void) const override { return HasRayTracedShadows(); }
	void OpaqueWorldDone(void) override;
	void LevelChanged(void) override;
	void SetTextureName(RhiBaseTexture *texture, const char *name) override;

	struct GrassTuft			// vertex format of wg_grass.cpp, one per instance
	{
		float position[3];
		int8_t normal[4];	// w = its kind
		float uv[2];
		uint32_t color;		// ground vertex colour (D3DCOLOR), alpha = how much grass grows here; 0 = none any more
		uint16_t rank;		// place in its cell's drawing order: distance thins out the last ones
		uint16_t seed;
	};
	struct TreeVertex { float position[3]; int8_t normal[4]; float uv[2]; uint8_t shape[4]; };	// of wg_trees.cpp

	static const int CASCADES = 3;		// shadow maps of growing size
	struct SmokeLight { float Position[4], Color[4], Spot[4]; };		// wg_smoke_shader.h

	// For the resources (wg_resources.cpp)
	bool Create_Image(GpuImage &image, WGPUTextureFormat format, unsigned width, unsigned height, unsigned levels, WGPUTextureUsage usage, unsigned samples = 1);
	void Destroy_Image(GpuImage &image);			// once the recorded commands are done with it
	WGPUBuffer Create_Buffer(size_t size, WGPUBufferUsage usage);
	void Destroy_Buffer(WGPUBuffer buffer);			// likewise
	void Mark_Used(uint64_t &used_in) const { used_in = Submission; }
	void Before_Change(uint64_t used_in) { if (used_in == Submission) Flush(); }
	WGPUQueue Get_Queue(void) const { return Queue; }
	bool Has_Bc(void) const { return HasBc; }

private:
	~Device();

	// wg_device.cpp
	void Set_Default_State(void);
	bool Create_Default_Targets(void);
	GpuImage *Color_Target(void);
	GpuImage *Depth_Target(void);
	bool Begin_Rendering(void);
	void End_Rendering(void);
	void Flush(void);
	void Forget_Bindings(void);
	void Clear_Part(const D3DRECT &area, DWORD flags, D3DCOLOR color, float z, DWORD stencil);
	void Blit(WGPUTextureView target, WGPUTextureFormat format, unsigned width, unsigned height, const RECT *area, GpuImage &source, const RECT *source_area, bool linear, bool gamma, unsigned samples = 1);

	// wg_scene.cpp
	bool World_Redirect(void) const { return InScene && RenderTarget == BackBuffer && (DepthStencil == nullptr || DepthStencil == AutoDepth); }
	bool Ensure_Scene_Targets(void);
	void Destroy_Scene_Targets(void);
	void Resolve_Scene(GpuImage &target, bool keep = false);
	void Filter(WGPUShaderModule module, GpuImage &target, GpuImage &source0, GpuImage &source1, float p0, float p1, float p2, float p3);
	bool Tone_Map(GpuImage &source, GpuImage &target);

	// How the fixed-function shader ends: as in D3D9, or with one of the effects that read the picture behind.
	enum class Special { NONE, PARTICLE, SMOKE, WATER, CLOUDS };

	// wg_water.cpp
	struct WaterDraw		// a water surface that waits for the rest of the opaque world
	{
		D3DMATRIX World, View, Projection, TextureTransforms[2];
		DWORD RenderStates[256], StageStates[2][33], SamplerStates[2][14];
		D3DMATERIAL9 Material;
		D3DLIGHT9 Lights[8];
		BOOL LightEnabled[8];
		RhiBaseTexture *Textures[2];
		VertexBuffer *Stream;
		IndexBuffer *Indices;
		UINT StreamOffset, StreamStride;
		DWORD FVF;
		RhiDrawLighting Lighting;
		D3DVIEWPORT9 Viewport;
		D3DPRIMITIVETYPE Type;
		INT BaseVertex;
		UINT MinIndex, NumVertices, StartIndex, PrimCount;
	};
	bool Is_Water(void) const;
	void Defer_Water(D3DPRIMITIVETYPE type, INT base_vertex, UINT min_index, UINT num_vertices, UINT start_index, UINT prim_count);
	void Swap_State(WaterDraw &draw);
	void Draw_Waiting_Water(void);
	void Drop_Waiting_Water(void);
	bool Prepare_Water(bool picture = true);
	void Destroy_Water_Targets(void);
	void Destroy_Water_Resources(void);
	void Shade_World(void);		// wg_shadows.cpp

	// wg_weather.cpp
	bool Create_Weather(void);
	void Destroy_Weather(void);
	void Write_Weather(const D3DMATRIX &view);
	int Sky_Draw(void);
	bool Prepare_Clouds(void);
	float Cloud_Shadow_Strength(void) const;
	bool Weather_On_Ground(void) const;
	void Draw_Weather_On_Ground(void);
	void Note_Water_Surface(size_t vertex_begin, UINT num_vertices);
	WGPURenderPipeline Get_Ground_Pipeline(const char *entry);

	// wg_grass.cpp
	struct GrassDraw			// a piece of the prelit level drawn in this frame
	{
		uint64_t Key, Shape;		// the piece at its place; the piece
		int Type;					// kind of grass, -1 none
		bool Blend, Wide;
		Texture *Ground;
		const Buffer *Vertices, *Indices;
		uint32_t Stride, ColorOffset, UvOffset;
		UINT FirstVertex, NumVertices, MinIndex, StartIndex, IndexCount;
		D3DMATRIX World;
	};
	struct GrassCell { float Centre[3]; float Radius; uint32_t First, Count; };
	struct GrassPatch			// the tufts of one grass layer
	{
		WGPUBuffer Buffer = nullptr;
		bool Touched = false;		// Tufts has changed since it was sent
		float Lo[2] = {}, Hi[2] = {};
		std::vector<GrassCell> Cells;
		std::vector<GrassTuft> Tufts;
	};
	struct GrassTriangle { float P[9]; };
	uint64_t Grass_Draw_Key(uint32_t start_index, uint32_t index_count) const;
	void Grass_Record_Draw(UINT first_vertex, UINT num_vertices, UINT min_index, UINT start_index, UINT index_count);
	void Grass_Add_Cover(const GrassDraw &draw);
	void Grass_Plant(GrassPatch &patch, const GrassDraw &draw, const std::vector<const GrassDraw *> &later);
	void Grass_Store(GrassPatch &patch, std::vector<GrassTuft> &tufts, uint32_t random);
	void Forget_Grass(void);
	bool Create_Grass_Resources(void);
	void Destroy_Plants(void);
	WGPURenderPipeline Get_Plant_Pipeline(bool leaves);
	void Draw_Grass(void);

	// wg_trees.cpp
	struct TreeMesh				// the fuller crown made from one draw's cards (a trunk: only its box)
	{
		WGPUBuffer Buffer = nullptr;
		uint32_t IndexOffset = 0, IndexCount = 0;
		float Lo[3] = {}, Hi[3] = {};
		float Color[3] = { 1.0f, 1.0f, 1.0f };		// average vertex colour
		float Branch = 0.0f;		// movement of the branch tips (m)
		float Cover[8] = {};		// per mip of the picture (Tree_Coverage)
		const Texture *CoverOf = nullptr;
		UINT CoverSize = 0;
		bool Built = false;
	};
	struct TreeSite { float X = 0.0f, Y = 0.0f, Foot = 1e30f, Sway = 0.0f; bool Leaves = false; };	// one standing tree
	class TreeSway				// leans a trunk's draw with the wind while it lives
	{
	public:
		TreeSway(Device &device, size_t vertex_begin, UINT num_vertices);
		~TreeSway();
	private:
		Device &Dev;
		D3DMATRIX World;
		bool Leans = false;
	};
	static int Tree_Kind(const std::string &name);
	static void Tree_Coverage(Texture &texture, uint32_t ref, float cover[8]);
	void Tree_Lean(const TreeSite &site, float lean[2]);
	TreeSite &Tree_Find_Site(const D3DMATRIX &world, const float lo[3], const float hi[3]);
	void Tree_Build(TreeMesh &mesh, const uint8_t *vertices, uint32_t stride, uint32_t uv_offset, uint32_t count,
		const uint8_t *indices, bool wide, uint32_t index_count, uint32_t min_index, int kind);
	bool Draw_Leaves(size_t vertex_begin, UINT num_vertices, UINT min_index, UINT start_index, UINT index_count);
	void Forget_Trees(void);

	// wg_particles.cpp
	bool Create_Particle_Resources(void);
	bool Prepare_Smoke(void);			// wg_smoke.cpp
	void Forget_Smoke_Group(void);
	void Destroy_Smoke_Resources(void);
	bool Create_Fog(void);			// wg_fog.cpp
	WGPURenderPipeline Get_Fog_Pipeline(bool apply);
	void Draw_Fog(void);
	void Forget_Fog_Groups(void);
	void Destroy_Fog(void);
	float Surface_Mark(void) const;		// wg_reflections.cpp
	WGPURenderPipeline Get_Reflection_Pipeline(const char *entry, bool apply);
	void Draw_Reflections(void);
	void Destroy_Reflection_Targets(void);
	void Destroy_Reflections(void);
	void Destroy_Particle_Targets(void);
	void Destroy_Particle_Resources(void);
	int Particle_Kind(void) const;
	static float Soft_Fade(void);
	bool Copy_Scene_Depth(void);

	// wg_shadows.cpp
	struct Sphere { float Centre[3], Radius; };
	struct ShadowCaster		// a draw that casts a shadow
	{
		WGPUBuffer Vertices = nullptr, Indices = nullptr;
		WGPUBindGroup Textures = nullptr;		// with holes (alpha test)
		uint32_t VertexOffset = 0, Stride = 0, UvOffset = 0, FirstIndex = 0, IndexCount = 0;
		int32_t FirstVertex = 0;
		D3DPRIMITIVETYPE Topology = D3DPT_TRIANGLELIST;
		bool Wide = false;			// 32 bit indices
		bool Moving = false;		// not part of the prelit level
		float Alpha[2] = {};		// compare function, reference
		D3DMATRIX World = {};
		float Centre[3] = {}, Radius = 0.0f;	// in the world
	};
	struct KeptCaster		// a piece of the level, also while out of sight
	{
		VertexBuffer *Vertices = nullptr;
		IndexBuffer *Indices = nullptr;
		Texture *Image = nullptr;
		WGPUSampler Sampler = nullptr;
		uint32_t VertexVersion = 0, IndexVersion = 0;
		uint64_t LastFrame = 0;
		ShadowCaster Caster;
	};
	bool Marks(const GpuImage &target) const { return Marking && &target == &SceneColor; }
	static bool Uv_Offset(DWORD fvf, DWORD set, uint32_t &offset);		// wg_draw.cpp
	void Place_Cascades(void);
	bool Create_Shading_Layouts(void);
	bool Create_Shadow_Maps(unsigned size);
	bool Create_Shadow_Resources(void);
	void Destroy_Shadow_Resources(void);
	void Note_Caster(ShadowCaster &caster, size_t vertex_begin, UINT num_vertices);
	void Add_Kept_Casters(void);
	static void Release_Kept(KeptCaster &kept);
	void Forget_Kept_Casters(void);
	void Drop_Pending_Casters(void);
	bool In_Cascade(const ShadowCaster &caster, int cascade) const;
	bool Reaches_Shadows(const ShadowCaster &caster) const;
	WGPURenderPipeline Get_Shadow_Pipeline(const ShadowCaster &caster);
	void Render_Casters(bool all);
	WGPURenderPipeline Get_Shading_Pipeline(const char *code, const char *entry, WGPUTextureFormat format, unsigned samples, bool multiply);
	bool Prepare_Shading_Groups(bool occlusion);
	void Shade(GpuImage &target, WGPUBindGroup group, WGPURenderPipeline first, WGPURenderPipeline second);

	// wg_draw.cpp
	static const size_t CONSTANTS_SIZE = 1232;		// what a bind group of constants spans
	bool Create_Draw_Resources(void);
	void Destroy_Draw_Resources(void);
	WGPURenderPipeline Create_Pass_Pipeline(WGPUShaderModule module, WGPUTextureFormat format, unsigned samples, WGPUColorWriteMask mask, bool depth, bool write_z, bool write_stencil, bool marks = false);
	uint8_t *Allocate(Ring &ring, size_t size, size_t alignment, uint32_t &offset);
	bool Fits(size_t geometry_bytes) const;
	bool Alpha_To_Coverage(const GpuImage &target) const;
	WGPURenderPipeline Get_Pipeline(D3DPRIMITIVETYPE type, const GpuImage &target, Special special);
	WGPUSampler Get_Sampler(unsigned stage);
	WGPUSampler Get_Clamp_Sampler(bool linear);
	WGPUBindGroup Get_Texture_Group(GpuImage &image0, GpuImage &image1, WGPUSampler sampler0, WGPUSampler sampler1);

	std::atomic<ULONG> Refs{1};
	WGPUDevice Dev;
	WGPUQueue Queue = nullptr;
	WGPUInstance Instance = nullptr;
	WGPUSurface Canvas = nullptr;
	unsigned CanvasWidth = 0, CanvasHeight = 0;
	bool HasBc = false;
	D3DPRESENT_PARAMETERS Params;

	// Recording
	WGPUCommandEncoder Encoder = nullptr;
	WGPURenderPassEncoder Pass = nullptr;
	uint64_t Submission = 1;
	Ring Geometry;		// vertices and indices
	Ring Constants;
	DWORD PendingClear = 0;		// D3DCLEAR_* of the whole target, done when its pass begins
	D3DCOLOR ClearColor = 0;
	float ClearZ = 1.0f;
	DWORD ClearStencil = 0;
	std::vector<WGPUTexture> DeadTextures;
	std::vector<WGPUBuffer> DeadBuffers;
	uint32_t NextImageId = 1;

	// What the open pass has bound
	WGPURenderPipeline BoundPipeline = nullptr;
	WGPUBindGroup BoundTextures = nullptr;
	uint32_t BoundConstants = ~0u;
	WGPUBuffer BoundVertices = nullptr, BoundIndices = nullptr;
	uint32_t BoundVertexOffset = 0;
	bool BoundWideIndices = false;
	WGPUBindGroup BoundSceneCopies = nullptr;
	D3DVIEWPORT9 BoundViewport = {};
	DWORD BoundStencilRef = 0, BoundBlendFactor = 0;

	// Draw resources
	WGPUShaderModule FfpModule = nullptr, ClearModule = nullptr, BlitModule = nullptr;
	WGPUShaderModule BloomDownModule = nullptr, BloomUpModule = nullptr, ToneMapModule = nullptr;
	WGPUBindGroupLayout ConstantsLayout = nullptr, TexturesLayout = nullptr;
	WGPUPipelineLayout Layout = nullptr;
	WGPUBindGroup ConstantsGroup = nullptr;
	WGPUBuffer DefaultAttributes = nullptr;
	GpuImage Dummy;
	uint32_t LastConstants = ~0u;		// offset of the last draw's constants, if still in the ring
	std::unordered_map<uint64_t, WGPURenderPipeline> Pipelines;
	std::unordered_map<uint64_t, WGPUSampler> Samplers;
	struct TextureGroupKey
	{
		uint32_t Image0, Image1;
		WGPUSampler Sampler0, Sampler1;
		bool operator==(const TextureGroupKey &o) const { return Image0 == o.Image0 && Image1 == o.Image1 && Sampler0 == o.Sampler0 && Sampler1 == o.Sampler1; }
	};
	struct TextureGroupHash
	{
		size_t operator()(const TextureGroupKey &k) const
		{
			uint64_t h = (uint64_t(k.Image0) << 32 | k.Image1) * 0x9E3779B97F4A7C15ull;
			h ^= (uint64_t(uintptr_t(k.Sampler0)) << 20 ^ uint64_t(uintptr_t(k.Sampler1))) * 0xC2B2AE3D27D4EB4Full;
			return size_t(h ^ (h >> 32));
		}
	};
	std::unordered_map<TextureGroupKey, WGPUBindGroup, TextureGroupHash> TextureGroups;

	// Targets
	Surface *BackBuffer = nullptr;
	Surface *AutoDepth = nullptr;
	Surface *RenderTarget = nullptr;
	Surface *DepthStencil = nullptr;
	GpuImage FittingDepth;		// for targets of another size than the depth buffer (WebGPU wants equal sizes)
	D3DVIEWPORT9 Viewport = {};
	// The 3D world is drawn into these if an effect needs it, then put into the back buffer (wg_scene.cpp).
	RhiRenderPhase Phase = RhiRenderPhase::DEFAULT;
	bool InScene = false;
	GpuImage SceneColor;
	GpuImage SceneDepth;
	GpuImage SceneResolved;		// the average of SceneColor's samples, for the tone mapping
	static const int BLOOM_LEVELS = 6;
	GpuImage BloomDown[BLOOM_LEVELS], BloomUp[BLOOM_LEVELS];
	float Ramp[64][4];

	// Soft particles (wg_particles.cpp)
	bool WorldCameraKnown = false, OpaqueDone = false;		// in this frame's world pass
	bool DepthCopyReady = false;
	GpuImage DepthCopy;
	WGPUBindGroupLayout SceneDepthLayout = nullptr, CopyDepthLayouts[2] = {};
	WGPUPipelineLayout SoftLayout = nullptr;
	WGPURenderPipeline CopyDepthPipelines[2] = {};
	WGPUBindGroup CopyDepthGroup = nullptr, DepthCopyGroup = nullptr;

	// Lit smoke (wg_smoke.cpp)
	std::vector<SmokeLight> SmokeLamps, SmokeFlashes;	// this frame's
	DWORD WorldAmbient = 0xFF404040;		// the light from everywhere, as things that move were lit with
	bool SmokeReady = false;
	unsigned SmokeFrames = 0;
	WGPUBuffer SmokeBuffer = nullptr;
	WGPUBindGroupLayout SmokeGroupLayout = nullptr;
	WGPUPipelineLayout SmokeLayout = nullptr;
	WGPUBindGroup SmokeGroup = nullptr;

	// Fog (wg_fog.cpp)
	bool LevelFogValid = false;		// the level's own, as its draws had it in this frame
	D3DCOLOR LevelFogColor = 0;
	float LevelFogStart = 0.0f, LevelFogEnd = 0.0f;
	GpuImage FogHalf;
	std::vector<std::pair<float, const SmokeLight *>> FogLamps;
	unsigned FogFrames = 0;
	std::vector<SmokeLight> FogVisible;
	std::vector<std::array<int, 4>> FogAreas;		// fields of the picture: first and last column, row
	std::vector<uint32_t> FogLists;
	WGPUBuffer FogBuffer = nullptr, FogLampBuffer = nullptr, FogListBuffer = nullptr;
	WGPUShaderModule FogModule = nullptr;
	WGPUBindGroupLayout FogGroupLayout = nullptr;
	WGPUPipelineLayout FogLayout = nullptr;
	WGPUBindGroup FogGroups[2] = {};
	std::unordered_map<uint64_t, WGPURenderPipeline> FogPipelines;

	// Reflections (wg_reflections.cpp)
	GpuImage ReflectionHalf;
	WGPUShaderModule ReflectionModules[2] = {};
	WGPUBindGroupLayout ReflectionGroupLayout = nullptr;
	WGPUPipelineLayout ReflectionLayouts[2] = {};
	WGPUBindGroup ReflectionGroups[2] = {};
	std::unordered_map<std::string, WGPURenderPipeline> ReflectionPipelines;

	// Water (wg_water.cpp)
	std::vector<WaterDraw> WaitingWater;
	bool WaterReady = false;
	GpuImage SceneBehind;		// the picture without water
	float WaterSun[4] = {};
	float SunColor[3] = { 1.0f, 1.0f, 1.0f };
	WGPUBuffer WaterBuffer = nullptr;
	WGPUBindGroupLayout WaterGroupLayout = nullptr;
	WGPUPipelineLayout WaterLayout = nullptr;
	WGPUBindGroup WaterGroup = nullptr;

	// Weather (wg_weather.cpp)
	RhiWeather Weather;
	bool WeatherValid = false, WeatherFailed = false;
	bool CloudsDrawn = false;	// the first of the two layers has come, in this frame
	float WeatherEye[3] = {};
	struct WaterBox { float Low[2], High[2], Top; };
	std::vector<WaterBox> WaterBoxes;		// water surfaces of the level, as far as they were seen
	GpuImage CloudNoise;
	std::vector<uint8_t> CloudCoarse;		// a small copy of it for GetSunThroughClouds
	WGPUBuffer WeatherBuffer = nullptr, ShelterBuffer = nullptr;
	WGPUSampler CloudSampler = nullptr;
	WGPUBindGroupLayout CloudGroupLayout = nullptr;
	WGPUPipelineLayout CloudLayout = nullptr, GroundLayouts[2] = {};
	WGPUBindGroup CloudGroup = nullptr;
	WGPUShaderModule GroundModules[2] = {};
	std::unordered_map<uint64_t, WGPURenderPipeline> GroundPipelines;

	// Grass and trees (wg_grass.cpp, wg_trees.cpp)
	std::vector<GrassDraw> GrassDraws;
	std::unordered_map<uint64_t, GrassPatch> GrassPatches;
	std::unordered_set<uint64_t> GrassSeen;			// cover draws already added
	std::unordered_map<uint64_t, uint32_t> GrassPlaces;	// how many places each cover geometry was seen at
	std::vector<GrassTriangle> GrassCover;
	std::unordered_map<int64_t, std::vector<uint32_t>> GrassCoverCells;
	size_t GrassTufts = 0;
	D3DVIEWPORT9 GrassViewport = {};
	DWORD GrassFogColor = 0;
	float GrassFog[4] = {};
	WGPUBuffer GrassIndices = nullptr;
	uint32_t GrassFirstIndex[3] = {}, GrassIndexCount[3] = {};
	WGPUSampler GrassSampler = nullptr;
	WGPUBindGroupLayout GrassGroundLayout = nullptr;
	WGPUPipelineLayout GrassLayout = nullptr;
	std::unordered_map<uint32_t, WGPUBindGroup> GrassGrounds;		// by GpuImage::Id
	std::unordered_map<uint64_t, WGPURenderPipeline> PlantPipelines;
	WGPUShaderModule PlantModules[2] = {};
	std::unordered_map<uint64_t, TreeMesh> TreeMeshes;
	std::unordered_map<uint64_t, TreeSite> TreeSites;
	float TreeTime = 0.0f;
	uint64_t TreeTimeFrame = 0;

	// Shadows and occlusion (wg_shadows.cpp)
	D3DMATRIX WorldView = {}, WorldProjection = {};
	RhiDrawLighting DrawLighting = RhiDrawLighting::UNKNOWN;
	RhiTraceMode TraceMode = RhiTraceMode::NORMAL;
	const void *DrawObject = nullptr;
	bool Marking = false;		// the opaque world is being drawn: SceneMarks is a target too
	bool ClearMarks = false;
	GpuImage SceneMarks;
	GpuImage Occlusion[2];		// half size
	bool SunValid = false;		// there are shadow maps in this frame
	float SunDirection[3] = {};
	D3DMATRIX CascadeFromWorld[CASCADES] = {};
	float CascadeRadius[CASCADES] = {};
	float ShadowDepth = 1.0f;
	uint64_t ShadowFrame = 0;
	unsigned ClearedLayers = 0;
	Ring Casters;
	std::vector<ShadowCaster> PendingCasters;
	std::vector<uint32_t> CasterOrder;
	std::unordered_set<uint64_t> NotedCasters;
	std::unordered_map<uint64_t, KeptCaster> Kept;
	std::unordered_map<uint64_t, Sphere> CasterBounds;
	WGPUTexture ShadowMaps = nullptr;
	WGPUTextureView ShadowMapsView = nullptr, ShadowLayerViews[CASCADES * 2] = {};
	unsigned ShadowMapSize = 0;
	WGPUShaderModule ShadowModule = nullptr;
	WGPUSampler ShadowSampler = nullptr;
	WGPUBuffer CascadeBuffer = nullptr, ShadingBuffer = nullptr;
	WGPUBindGroupLayout CasterLayout = nullptr, ShadingLayouts[2] = {};
	WGPUPipelineLayout CasterPipelineLayout = nullptr, ShadingPipelineLayouts[2] = {};
	WGPUBindGroup CasterGroup = nullptr, ShadingGroups[2] = {};
	uint64_t ShadingGroupsFor = 0;
	std::unordered_map<uint64_t, WGPURenderPipeline> ShadowPipelines;
	std::unordered_map<uint64_t, WGPUShaderModule> ShadingModules;

	// D3D9 state
	D3DMATRIX Transforms[512];
	DWORD RenderStates[256];
	DWORD StageStates[8][33];
	DWORD SamplerStates[8][14];
	D3DMATERIAL9 Material;
	D3DLIGHT9 Lights[8];
	BOOL LightEnabled[8];
	RhiBaseTexture *Textures[8] = {};
	VertexBuffer *Stream = nullptr;
	UINT StreamOffset = 0;
	UINT StreamStride = 0;
	IndexBuffer *Indices = nullptr;
	DWORD FVF = 0;
};

} // namespace wgrhi
