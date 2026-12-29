/*
 * The 3D drawn by the graphics chip (../gpu.h), with Direct3D 11's compute
 * programs, which Windows 10 has. The two libraries are opened when they are
 * needed: without them, or with a chip too old, the processor draws.
 */
#define COBJMACROS
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <d3d11.h>
#include <d3dcompiler.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../gpu.h"

#define KH_SHADER(...) #__VA_ARGS__
static const char program[] =
#include "../raster_hlsl.h"
    ;

static const GUID dxgi_device = {0x54ec77fa, 0x1377, 0x44e6, {0x8c, 0x32, 0x88, 0xfd, 0x5f, 0x44, 0xc8, 0x4c}};
static ID3D11Device *device;
static ID3D11DeviceContext *context;
static ID3D11ComputeShader *draw, *make, *cut;
static ID3D11Buffer *settings, *back;

/* A list of numbers of 32 bits, read one or four at a time: written by the processor each time, or kept by the chip. */
typedef struct {
    ID3D11Buffer *buffer;
    ID3D11ShaderResourceView *read;
    ID3D11UnorderedAccessView *write;
} List;
static List heads, points, tiles, texels, cuts, memory, picture;
#define PIXELS (342 * 4 * 192 * 4)

static int list_new(List *l, unsigned count, int four, int kept)
{
    D3D11_BUFFER_DESC d = {.ByteWidth = count * 4, .Usage = kept ? D3D11_USAGE_DEFAULT : D3D11_USAGE_DYNAMIC,
                           .BindFlags = D3D11_BIND_SHADER_RESOURCE | (kept ? D3D11_BIND_UNORDERED_ACCESS : 0),
                           .CPUAccessFlags = kept ? 0 : D3D11_CPU_ACCESS_WRITE, .MiscFlags = D3D11_RESOURCE_MISC_BUFFER_STRUCTURED,
                           .StructureByteStride = four ? 16 : 4};
    return SUCCEEDED(ID3D11Device_CreateBuffer(device, &d, 0, &l->buffer))
           && SUCCEEDED(ID3D11Device_CreateShaderResourceView(device, (ID3D11Resource *)l->buffer, 0, &l->read))
           && (!kept || SUCCEEDED(ID3D11Device_CreateUnorderedAccessView(device, (ID3D11Resource *)l->buffer, 0, &l->write)));
}

static int list_fill(const List *l, const void *from, unsigned bytes)
{
    D3D11_MAPPED_SUBRESOURCE to;
    if (FAILED(ID3D11DeviceContext_Map(context, (ID3D11Resource *)l->buffer, 0, D3D11_MAP_WRITE_DISCARD, 0, &to)))
        return 0;
    memcpy(to.pData, from, bytes);
    ID3D11DeviceContext_Unmap(context, (ID3D11Resource *)l->buffer, 0);
    return 1;
}

static ID3D11ComputeShader *compile(pD3DCompile with, const char *entry, char *what, unsigned size)
{
    ID3DBlob *code = 0, *errors = 0;
    ID3D11ComputeShader *made = 0;
    if (FAILED(with(program, sizeof program - 1, 0, 0, 0, entry, "cs_5_0", D3DCOMPILE_OPTIMIZATION_LEVEL3 | D3DCOMPILE_IEEE_STRICTNESS, 0, &code, &errors))) {
        snprintf(what, size, "the program %s: %.150s", entry, errors ? (const char *)ID3D10Blob_GetBufferPointer(errors) : "not compiled");
        if (errors && getenv("KH_GPU"))
            fprintf(stderr, "%s\n", (const char *)ID3D10Blob_GetBufferPointer(errors));
    } else if (FAILED(ID3D11Device_CreateComputeShader(device, ID3D10Blob_GetBufferPointer(code), ID3D10Blob_GetBufferSize(code), 0, &made))) {
        snprintf(what, size, "the program %s was refused", entry);
    }
    if (code)
        ID3D10Blob_Release(code);
    if (errors)
        ID3D10Blob_Release(errors);
    return made;
}

static void open_clocks(void);

static int direct3d_open(char *what, unsigned size)
{
    HMODULE direct3d = LoadLibraryW(L"d3d11.dll"), compiler = LoadLibraryW(L"d3dcompiler_47.dll");
    PFN_D3D11_CREATE_DEVICE create = direct3d ? (PFN_D3D11_CREATE_DEVICE)(void *)GetProcAddress(direct3d, "D3D11CreateDevice") : 0;
    pD3DCompile with = compiler ? (pD3DCompile)(void *)GetProcAddress(compiler, "D3DCompile") : 0;
    if (!create || !with) {
        snprintf(what, size, "no Direct3D 11");
        return 0;
    }
    /* KH_GPU=warp: Microsoft's own, which any computer has, but drawn by the processor: for the tests. */
    const char *asked = getenv("KH_GPU");
    int warp = asked && !strcmp(asked, "warp");
    D3D_FEATURE_LEVEL level = D3D_FEATURE_LEVEL_11_0;
    HRESULT r = create(0, warp ? D3D_DRIVER_TYPE_WARP : D3D_DRIVER_TYPE_HARDWARE, 0, 0, &level, 1, D3D11_SDK_VERSION, &device, 0, &context);
    if (FAILED(r)) {
        snprintf(what, size, "no chip for Direct3D 11 (%lx)", (unsigned long)r);
        return 0;
    }
    IDXGIDevice *dxgi = 0;
    IDXGIAdapter *adapter = 0;
    DXGI_ADAPTER_DESC about = {0};
    if (SUCCEEDED(ID3D11Device_QueryInterface(device, &dxgi_device, (void **)&dxgi)) && SUCCEEDED(IDXGIDevice_GetAdapter(dxgi, &adapter)))
        IDXGIAdapter_GetDesc(adapter, &about);
    if (about.VendorId == 0x1414 && !asked) { /* Windows without the chip's driver: slower than our own */
        snprintf(what, size, "no driver for the graphics chip");
        return 0;
    }
    char name[128] = "";
    WideCharToMultiByte(CP_UTF8, 0, about.Description, -1, name, sizeof name, 0, 0);
    D3D11_BUFFER_DESC set = {.ByteWidth = GPU_PARAMS * 4, .Usage = D3D11_USAGE_DEFAULT, .BindFlags = D3D11_BIND_CONSTANT_BUFFER};
    D3D11_BUFFER_DESC reads = {.ByteWidth = PIXELS * 4, .Usage = D3D11_USAGE_STAGING, .CPUAccessFlags = D3D11_CPU_ACCESS_READ};
    if (FAILED(ID3D11Device_CreateBuffer(device, &set, 0, &settings)) || FAILED(ID3D11Device_CreateBuffer(device, &reads, 0, &back))
        || !list_new(&heads, GPU_HEADS, 1, 0) || !list_new(&points, GPU_POINTS, 1, 0) || !list_new(&tiles, GPU_TILES, 0, 0)
        || !list_new(&memory, GPU_MEMORY / 4, 0, 0) || !list_new(&texels, GPU_TEXELS, 0, 1) || !list_new(&cuts, GPU_TEXELS, 0, 1)
        || !list_new(&picture, PIXELS, 0, 1)) {
        snprintf(what, size, "no room in %.100s", name);
        return 0;
    }
    if (!(make = compile(with, "make", what, size)) || !(cut = compile(with, "cut", what, size)) || !(draw = compile(with, "draw", what, size)))
        return 0;
    snprintf(what, size, "%.100s", name);
    open_clocks();
    return 1;
}

/* Runs a program over so many pixels; what it writes to is not read meanwhile. */
static void run(ID3D11ComputeShader *with, const List *to, const unsigned *params, int width, int height)
{
    ID3D11ShaderResourceView *read[6] = {heads.read, points.read, tiles.read, to == &texels ? 0 : texels.read, to == &cuts ? 0 : cuts.read, memory.read};
    ID3D11UnorderedAccessView *none = 0;
    ID3D11DeviceContext_UpdateSubresource(context, (ID3D11Resource *)settings, 0, 0, params, 0, 0);
    ID3D11DeviceContext_CSSetUnorderedAccessViews(context, 0, 1, &none, 0);
    ID3D11DeviceContext_CSSetShaderResources(context, 0, 6, read);
    ID3D11DeviceContext_CSSetUnorderedAccessViews(context, 0, 1, &to->write, 0);
    ID3D11DeviceContext_CSSetConstantBuffers(context, 0, 1, &settings);
    ID3D11DeviceContext_CSSetShader(context, with, 0, 0);
    ID3D11DeviceContext_Dispatch(context, (unsigned)(width + 7) / 8, (unsigned)(height + 7) / 8, 1);
}

static int mapped; /* the last picture */
static ID3D11Query *clocks[3]; /* the chip's own: how fast it goes, then when a frame begins and ends; 0 when it has none */

static void open_clocks(void)
{
    for (int i = 0; i < 3; i++) {
        D3D11_QUERY_DESC is = {.Query = i ? D3D11_QUERY_TIMESTAMP : D3D11_QUERY_TIMESTAMP_DISJOINT};
        if (FAILED(ID3D11Device_CreateQuery(device, &is, &clocks[i]))) {
            clocks[0] = 0;
            return;
        }
    }
}

/* The seconds it worked on the picture that is there. */
static double direct3d_took(void)
{
    D3D11_QUERY_DATA_TIMESTAMP_DISJOINT rate = {0};
    UINT64 at[2] = {0};
    if (!clocks[0])
        return 0;
    for (int i = 0; i < 3; i++) {
        HRESULT r;
        int tries = 0;
        while ((r = ID3D11DeviceContext_GetData(context, (ID3D11Asynchronous *)clocks[i], i ? (void *)&at[i - 1] : &rate, i ? sizeof at[0] : sizeof rate, 0)) == S_FALSE
               && tries++ < 100)
            SwitchToThread(); /* it is done: only the answer is on its way */
        if (r != S_OK)
            return 0;
    }
    return rate.Disjoint || !rate.Frequency || at[1] < at[0] ? 0 : (double)(at[1] - at[0]) / (double)rate.Frequency;
}

static int direct3d_begin(const GpuFrame *g)
{
    unsigned params[GPU_PARAMS];
    if (mapped)
        ID3D11DeviceContext_Unmap(context, (ID3D11Resource *)back, 0);
    mapped = 0;
    if (!list_fill(&heads, g->heads, g->head_count * 4) || !list_fill(&points, g->points, g->point_count * 4)
        || !list_fill(&tiles, g->tiles, g->tile_count * 4) || (g->memory && !list_fill(&memory, g->memory, GPU_MEMORY)))
        return 0;
    memcpy(params, g->params, sizeof params);
    if (clocks[0]) {
        ID3D11DeviceContext_Begin(context, (ID3D11Asynchronous *)clocks[0]);
        ID3D11DeviceContext_End(context, (ID3D11Asynchronous *)clocks[1]);
    }
    for (int step = 0; step < 1 + (g->params[3] != 0); step++)
        for (int i = 0; i < g->texture_count; i++) {
            const GpuTexture *t = &g->textures[i];
            params[12] = t->at, params[13] = t->param, params[14] = t->palbase, params[15] = t->width;
            run(step ? cut : make, step ? &cuts : &texels, params, (int)t->width, (int)t->height);
        }
    run(draw, &picture, params, g->width, g->height);
    D3D11_BOX part = {0, 0, 0, (unsigned)(g->width * g->height) * 4, 1, 1};
    ID3D11DeviceContext_CopySubresourceRegion(context, (ID3D11Resource *)back, 0, 0, 0, 0, (ID3D11Resource *)picture.buffer, 0, &part);
    if (clocks[0]) {
        ID3D11DeviceContext_End(context, (ID3D11Asynchronous *)clocks[2]);
        ID3D11DeviceContext_End(context, (ID3D11Asynchronous *)clocks[0]);
    }
    ID3D11DeviceContext_Flush(context); /* it begins now, not when it is waited for */
    return 1;
}

static const unsigned *direct3d_end(void)
{
    D3D11_MAPPED_SUBRESOURCE from;
    if (FAILED(ID3D11DeviceContext_Map(context, (ID3D11Resource *)back, 0, D3D11_MAP_READ, 0, &from))) /* waits for the chip */
        return 0;
    mapped = 1;
    return from.pData;
}

const GpuEngine gpu_system = {"Direct3D 11", direct3d_open, direct3d_begin, direct3d_end, direct3d_took};
