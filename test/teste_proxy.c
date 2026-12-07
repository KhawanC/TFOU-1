/*
 * Teste do proxy fora do jogo: este exe importa d3d12.dll, entao carrega o
 * tlou-fix copiado para a mesma pasta. Cria device na GPU real e exercita os hooks.
 * Saida 0 = tudo ok.
 */
#define COBJMACROS
#define WIDL_C_INLINE_WRAPPERS
#define INITGUID
#include <windows.h>
#include <initguid.h>
#include <d3d12.h>
#include <dxgi1_6.h>
#include <stdio.h>

#define CHECK(x, msg) do { HRESULT _h = (x); printf("%-46s 0x%08lx %s\n", msg, (unsigned long)_h, SUCCEEDED(_h) ? "ok" : "FALHOU"); if (FAILED(_h)) falhas++; } while (0)

int main(void) {
    int falhas = 0;
    HMODULE m = GetModuleHandleA("d3d12.dll");
    printf("d3d12 carregado tem TlouFixVersion: %s\n", GetProcAddress(m, "TlouFixVersion") ? "sim" : "NAO");
    if (!GetProcAddress(m, "TlouFixVersion")) falhas++;

    ID3D12Device *dev = NULL;
    CHECK(D3D12CreateDevice(NULL, D3D_FEATURE_LEVEL_12_0, &IID_ID3D12Device, (void **)&dev), "D3D12CreateDevice");
    if (!dev) return 1;

    /* committed render target 2560x1440 (deve receber prioridade alta) */
    D3D12_HEAP_PROPERTIES hp = {D3D12_HEAP_TYPE_DEFAULT};
    D3D12_RESOURCE_DESC rt = {D3D12_RESOURCE_DIMENSION_TEXTURE2D, 0, 2560, 1440, 1, 1, DXGI_FORMAT_R16G16B16A16_FLOAT,
                              {1, 0}, D3D12_TEXTURE_LAYOUT_UNKNOWN, D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET};
    ID3D12Resource *r1 = NULL;
    CHECK(ID3D12Device_CreateCommittedResource(dev, &hp, D3D12_HEAP_FLAG_NONE, &rt, D3D12_RESOURCE_STATE_RENDER_TARGET,
                                               NULL, &IID_ID3D12Resource, (void **)&r1), "CreateCommittedResource (RT 28 MB)");

    /* textura comum 4096x4096 (prioridade normal) */
    D3D12_RESOURCE_DESC tx = rt;
    tx.Width = tx.Height = 4096; tx.Format = DXGI_FORMAT_BC7_UNORM; tx.Flags = 0;
    ID3D12Resource *r2 = NULL;
    CHECK(ID3D12Device_CreateCommittedResource(dev, &hp, D3D12_HEAP_FLAG_NONE, &tx, D3D12_RESOURCE_STATE_COMMON, NULL,
                                               &IID_ID3D12Resource, (void **)&r2), "CreateCommittedResource (textura)");

    /* heap de 128 MB + placed RT (heap deve receber prioridade alta) */
    D3D12_HEAP_DESC hd = {128ull << 20, {D3D12_HEAP_TYPE_DEFAULT}, 0, D3D12_HEAP_FLAG_ALLOW_ONLY_RT_DS_TEXTURES};
    ID3D12Heap *heap = NULL;
    CHECK(ID3D12Device_CreateHeap(dev, &hd, &IID_ID3D12Heap, (void **)&heap), "CreateHeap (128 MB)");
    ID3D12Resource *r3 = NULL;
    if (heap)
        CHECK(ID3D12Device_CreatePlacedResource(dev, heap, 0, &rt, D3D12_RESOURCE_STATE_RENDER_TARGET, NULL,
                                                &IID_ID3D12Resource, (void **)&r3), "CreatePlacedResource (RT)");

    /* PSO library vazia: LoadComputePipeline deve dar "erro" (miss) */
    ID3D12Device1 *dev1 = NULL;
    CHECK(ID3D12Device_QueryInterface(dev, &IID_ID3D12Device1, (void **)&dev1), "QueryInterface Device1");
    if (dev1) {
        ID3D12PipelineLibrary *lib = NULL;
        CHECK(ID3D12Device1_CreatePipelineLibrary(dev1, NULL, 0, &IID_ID3D12PipelineLibrary, (void **)&lib),
              "CreatePipelineLibrary (vazia)");
        if (lib) {
            D3D12_COMPUTE_PIPELINE_STATE_DESC cd = {0};
            ID3D12PipelineState *ps = NULL;
            HRESULT h = ID3D12PipelineLibrary_LoadComputePipeline(lib, L"inexistente", &cd, &IID_ID3D12PipelineState, (void **)&ps);
            printf("%-46s 0x%08lx (esperado: erro)\n", "LoadComputePipeline (miss)", (unsigned long)h);
            ID3D12PipelineLibrary_Release(lib);
        }
        ID3D12Device1_Release(dev1);
    }

    /* swapchain numa janela escondida + 1 Present: valida o caminho DXGI (nativo ou DXVK) */
    {
        D3D12_COMMAND_QUEUE_DESC qd = {D3D12_COMMAND_LIST_TYPE_DIRECT};
        ID3D12CommandQueue *q = NULL;
        CHECK(ID3D12Device_CreateCommandQueue(dev, &qd, &IID_ID3D12CommandQueue, (void **)&q), "CreateCommandQueue");
        HWND w = CreateWindowExA(0, "STATIC", "teste", WS_OVERLAPPEDWINDOW, 0, 0, 640, 360, NULL, NULL, NULL, NULL);
        IDXGIFactory2 *f = NULL;
        CHECK(CreateDXGIFactory2(0, &IID_IDXGIFactory2, (void **)&f), "CreateDXGIFactory2");
        if (q && f && w) {
            DXGI_SWAP_CHAIN_DESC1 sd = {640, 360, DXGI_FORMAT_R8G8B8A8_UNORM, FALSE, {1, 0},
                                        DXGI_USAGE_RENDER_TARGET_OUTPUT, 2, DXGI_SCALING_STRETCH,
                                        DXGI_SWAP_EFFECT_FLIP_DISCARD, DXGI_ALPHA_MODE_UNSPECIFIED, 0};
            IDXGISwapChain1 *sc = NULL;
            CHECK(IDXGIFactory2_CreateSwapChainForHwnd(f, (IUnknown *)q, w, &sd, NULL, NULL, &sc), "CreateSwapChainForHwnd");
            if (sc) {
                CHECK(IDXGISwapChain1_Present(sc, 0, 0), "Present");
                IDXGISwapChain1_Release(sc);
            }
        }
        if (f) IDXGIFactory2_Release(f);
        if (q) ID3D12CommandQueue_Release(q);
        if (w) DestroyWindow(w);
    }

    Sleep(2500); /* deixa o monitor gravar 2 linhas */
    if (r3) ID3D12Resource_Release(r3);
    if (heap) ID3D12Heap_Release(heap);
    if (r2) ID3D12Resource_Release(r2);
    if (r1) ID3D12Resource_Release(r1);
    ULONG refs = ID3D12Device_Release(dev);
    printf("refs restantes no device: %lu\n", refs);
    printf("%s\n", falhas ? "TESTE FALHOU" : "TESTE OK");
    return falhas;
}
