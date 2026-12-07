/*
 * tlou-fix: proxy de d3d12.dll para The Last of Us Part I (PC).
 *
 * Fica na pasta do jogo como d3d12.dll, carrega o d3d12.dll real do System32 e
 * repassa todas as funcoes. Em D3D12CreateDevice, troca entradas da vtable do
 * device para:
 *   1. Registrar alocacoes de memoria de GPU (recursos e heaps) por categoria.
 *   2. Registrar o orcamento de VRAM do Windows (DXGI) a cada intervalo.
 *   3. Medir criacao de PSOs (shaders) e acertos/erros da PSO library do jogo.
 *   4. (opcional) Dar prioridade de residencia ALTA a render targets, depth e UAVs,
 *      para que, quando a VRAM estoura, o Windows mova texturas para a RAM antes
 *      dos recursos que todo frame le e escreve.
 *
 * Tudo e configuravel em tlou-fix.ini. Remover d3d12.dll + tlou-fix.ini desfaz o mod.
 */
#define COBJMACROS
#define WIDL_C_INLINE_WRAPPERS /* metodos COM que retornam struct (GetDesc, GetAdapterLuid...) */
#define WIN32_LEAN_AND_MEAN
#define INITGUID
#include <windows.h>
#include <initguid.h>
#include <d3d12.h>
#include <dxgi1_6.h>
#include <stdarg.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <winternl.h>

#define TLOU_FIX_VERSION "0.3.0"

/* ------------------------------------------------------------------ */
/* Repasse dos exports para o d3d12.dll real                            */
/* ------------------------------------------------------------------ */
#define FORWARDED(X)                                   \
    X(D3D12CoreCreateLayeredDevice)                    \
    X(D3D12CoreGetLayeredDeviceSize)                   \
    X(D3D12CoreRegisterLayers)                         \
    X(D3D12CreateRootSignatureDeserializer)            \
    X(D3D12CreateVersionedRootSignatureDeserializer)   \
    /* D3D12DeviceRemovedExtendedData (@108) e uma variavel, nao funcao: nao repassada. */ \
    X(D3D12EnableExperimentalFeatures)                 \
    X(D3D12GetDebugInterface)                          \
    X(D3D12GetInterface)                               \
    X(D3D12PIXEventsReplaceBlock)                      \
    X(D3D12PIXGetThreadInfo)                           \
    X(D3D12PIXNotifyWakeFromFenceSignal)               \
    X(D3D12PIXReportCounter)                           \
    X(D3D12SerializeRootSignature)                     \
    X(D3D12SerializeVersionedRootSignature)            \
    X(GetBehaviorValue)                                \
    X(SetAppCompatStringPointer)

#define DECLARE_PTR(n) __attribute__((used)) void *p_##n;
FORWARDED(DECLARE_PTR)

/* Stub em assembly: salta direto para a funcao real, preservando todos os argumentos. */
#define DECLARE_STUB(n) __asm__(".globl fwd_" #n "\nfwd_" #n ":\n\tjmp *p_" #n "(%rip)\n");
FORWARDED(DECLARE_STUB)

typedef HRESULT(WINAPI *PFN_CreateDevice)(IUnknown *, D3D_FEATURE_LEVEL, REFIID, void **);
static PFN_CreateDevice real_D3D12CreateDevice;
static HMODULE g_real;

/* ------------------------------------------------------------------ */
/* Configuracao e log                                                  */
/* ------------------------------------------------------------------ */
static struct {
    int intervalo_ms;      /* log de orcamento/estatisticas */
    int prioridade_alta;   /* SetResidencyPriority HIGH em RT/DS/UAV */
    int log_pso;           /* medir criacao de PSO */
    int limite_pso_ms;     /* registrar PSOs individuais acima disso */
    int log_alocacao_mb;   /* registrar alocacoes individuais acima disso */
} cfg = {1000, 1, 1, 4, 64};

static wchar_t g_dir[MAX_PATH];
static HANDLE g_log = INVALID_HANDLE_VALUE;
static CRITICAL_SECTION g_log_cs;
static LARGE_INTEGER g_qpf, g_qpc0;

static double now_ms(void) {
    LARGE_INTEGER t;
    QueryPerformanceCounter(&t);
    return (double)(t.QuadPart - g_qpc0.QuadPart) * 1000.0 / (double)g_qpf.QuadPart;
}

static void logf_(const char *fmt, ...) {
    if (g_log == INVALID_HANDLE_VALUE) return;
    char buf[1024];
    SYSTEMTIME st;
    GetLocalTime(&st);
    int n = snprintf(buf, sizeof buf, "%02d:%02d:%02d.%03d [%9.1f s] ", st.wHour, st.wMinute, st.wSecond,
                     st.wMilliseconds, now_ms() / 1000.0);
    va_list ap;
    va_start(ap, fmt);
    n += vsnprintf(buf + n, sizeof buf - n - 2, fmt, ap);
    va_end(ap);
    if (n > (int)sizeof buf - 3) n = sizeof buf - 3;
    buf[n++] = '\r';
    buf[n++] = '\n';
    EnterCriticalSection(&g_log_cs);
    DWORD w;
    WriteFile(g_log, buf, (DWORD)n, &w, NULL);
    LeaveCriticalSection(&g_log_cs);
}

static void load_config(void) {
    wchar_t ini[MAX_PATH];
    swprintf(ini, MAX_PATH, L"%ls\\tlou-fix.ini", g_dir);
    cfg.intervalo_ms = GetPrivateProfileIntW(L"geral", L"IntervaloLogMs", cfg.intervalo_ms, ini);
    cfg.log_alocacao_mb = GetPrivateProfileIntW(L"geral", L"LogAlocacaoAcimaMB", cfg.log_alocacao_mb, ini);
    cfg.prioridade_alta = GetPrivateProfileIntW(L"residencia", L"PrioridadeAltaRenderTargets", cfg.prioridade_alta, ini);
    cfg.log_pso = GetPrivateProfileIntW(L"pso", L"MedirPso", cfg.log_pso, ini);
    cfg.limite_pso_ms = GetPrivateProfileIntW(L"pso", L"LogPsoAcimaMs", cfg.limite_pso_ms, ini);
    if (cfg.intervalo_ms < 100) cfg.intervalo_ms = 100;
}

/* Usado no lugar de exports que o d3d12.dll do sistema nao tenha (Windows antigo). */
static HRESULT WINAPI nao_implementado(void) { return E_NOTIMPL; }

/* ------------------------------------------------------------------ */
/* Estatisticas (contadores atomicos, zerados a cada intervalo)         */
/* ------------------------------------------------------------------ */
enum { C_RTDS, C_UAV, C_TEX, C_BUF, C_UPLOAD, C_SYSMEM, C_COUNT };
static const char *cat_nome[C_COUNT] = {"rt/ds", "uav", "textura", "buffer", "upload/readback", "sysmem-custom"};

typedef struct {
    volatile LONG64 n, bytes;
} contador;

static contador st_commit[C_COUNT], st_heap_vram, st_heap_sys, st_placed_prio;
static contador st_pso, st_pso_us, st_lib_hit, st_lib_miss, st_lib_store;
static volatile LONG64 tot_commit_bytes, tot_heap_bytes, tot_pso;
static volatile LONG64 pso_max_us;

static void add(contador *c, LONG64 bytes) {
    InterlockedIncrement64(&c->n);
    InterlockedAdd64(&c->bytes, bytes);
}

static void max64(volatile LONG64 *dst, LONG64 v) {
    LONG64 cur = *dst;
    while (v > cur) {
        LONG64 prev = InterlockedCompareExchange64(dst, v, cur);
        if (prev == cur) break;
        cur = prev;
    }
}

static int categoria(const D3D12_HEAP_PROPERTIES *hp, const D3D12_RESOURCE_DESC *d) {
    if (hp) {
        if (hp->Type == D3D12_HEAP_TYPE_UPLOAD || hp->Type == D3D12_HEAP_TYPE_READBACK) return C_UPLOAD;
        if (hp->Type == D3D12_HEAP_TYPE_CUSTOM && hp->MemoryPoolPreference == D3D12_MEMORY_POOL_L0) return C_SYSMEM;
    }
    if (d->Flags & (D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET | D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL)) return C_RTDS;
    if (d->Flags & D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS) return C_UAV;
    return d->Dimension == D3D12_RESOURCE_DIMENSION_BUFFER ? C_BUF : C_TEX;
}

static int quer_prioridade(const D3D12_RESOURCE_DESC *d) {
    return (d->Flags & (D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET | D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL |
                        D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS)) != 0;
}

/* Conjunto simples de heaps que ja receberam prioridade (evita chamadas repetidas). */
#define HEAPSET 8192
static void *volatile heapset[HEAPSET];
static int heap_marcar(void *p) {
    uintptr_t h = ((uintptr_t)p >> 6) * 0x9E3779B97F4A7C15ull;
    for (int i = 0; i < 16; i++) {
        size_t k = (h + i) & (HEAPSET - 1);
        void *cur = InterlockedCompareExchangePointer((PVOID *)&heapset[k], p, NULL);
        if (cur == NULL) return 1;   /* novo */
        if (cur == p) return 0;      /* ja marcado */
    }
    return 1; /* tabela cheia nessa regiao: marca de novo, custo baixo */
}

/* ------------------------------------------------------------------ */
/* Hooks na vtable                                                      */
/* ------------------------------------------------------------------ */
#define VIDX(iface, m) (offsetof(iface##Vtbl, m) / sizeof(void *))

static void **g_dev_vtbl;
static int g_has_dev1;

static void patch(void **vtbl, size_t idx, void *hook, void **orig) {
    DWORD old;
    if (*orig) return;
    if (!VirtualProtect(&vtbl[idx], sizeof(void *), PAGE_READWRITE, &old)) return;
    *orig = vtbl[idx];
    vtbl[idx] = hook;
    VirtualProtect(&vtbl[idx], sizeof(void *), old, &old);
}

static void set_high(ID3D12Device *dev, ID3D12Pageable *obj) {
    if (!g_has_dev1 || !obj) return;
    D3D12_RESIDENCY_PRIORITY pr = D3D12_RESIDENCY_PRIORITY_HIGH;
    ID3D12Pageable *list[1] = {obj};
    ((ID3D12Device1 *)dev)->lpVtbl->SetResidencyPriority((ID3D12Device1 *)dev, 1, list, &pr);
}

static UINT64 tamanho(ID3D12Device *dev, const D3D12_RESOURCE_DESC *d) {
    D3D12_RESOURCE_ALLOCATION_INFO info = ID3D12Device_GetResourceAllocationInfo(dev, 0, 1, d);
    return info.SizeInBytes == UINT64_MAX ? 0 : info.SizeInBytes;
}

static void registrar_commit(ID3D12Device *dev, const D3D12_HEAP_PROPERTIES *hp, const D3D12_RESOURCE_DESC *d,
                             void **ppv) {
    UINT64 sz = tamanho(dev, d);
    int c = categoria(hp, d);
    add(&st_commit[c], (LONG64)sz);
    InterlockedAdd64(&tot_commit_bytes, (LONG64)sz);
    if (sz >= (UINT64)cfg.log_alocacao_mb << 20)
        logf_("alocacao grande: committed %s %llux%u fmt=%d %.1f MB", cat_nome[c], (unsigned long long)d->Width,
              d->Height, d->Format, sz / 1048576.0);
    if (cfg.prioridade_alta && ppv && *ppv && c != C_UPLOAD && c != C_SYSMEM && quer_prioridade(d))
        set_high(dev, (ID3D12Pageable *)*ppv);
}

/* -- CreateCommittedResource -- */
typedef HRESULT(STDMETHODCALLTYPE *PFN_CCR)(ID3D12Device *, const D3D12_HEAP_PROPERTIES *, D3D12_HEAP_FLAGS,
                                            const D3D12_RESOURCE_DESC *, D3D12_RESOURCE_STATES,
                                            const D3D12_CLEAR_VALUE *, REFIID, void **);
static PFN_CCR o_CCR;
static HRESULT STDMETHODCALLTYPE h_CCR(ID3D12Device *This, const D3D12_HEAP_PROPERTIES *hp, D3D12_HEAP_FLAGS hf,
                                       const D3D12_RESOURCE_DESC *d, D3D12_RESOURCE_STATES s,
                                       const D3D12_CLEAR_VALUE *cv, REFIID riid, void **ppv) {
    HRESULT hr = o_CCR(This, hp, hf, d, s, cv, riid, ppv);
    if (SUCCEEDED(hr) && d) registrar_commit(This, hp, d, ppv);
    return hr;
}

/* -- CreateCommittedResource1 (Device4) -- */
typedef HRESULT(STDMETHODCALLTYPE *PFN_CCR1)(ID3D12Device4 *, const D3D12_HEAP_PROPERTIES *, D3D12_HEAP_FLAGS,
                                             const D3D12_RESOURCE_DESC *, D3D12_RESOURCE_STATES,
                                             const D3D12_CLEAR_VALUE *, ID3D12ProtectedResourceSession *, REFIID,
                                             void **);
static PFN_CCR1 o_CCR1;
static HRESULT STDMETHODCALLTYPE h_CCR1(ID3D12Device4 *This, const D3D12_HEAP_PROPERTIES *hp, D3D12_HEAP_FLAGS hf,
                                        const D3D12_RESOURCE_DESC *d, D3D12_RESOURCE_STATES s,
                                        const D3D12_CLEAR_VALUE *cv, ID3D12ProtectedResourceSession *ps,
                                        REFIID riid, void **ppv) {
    HRESULT hr = o_CCR1(This, hp, hf, d, s, cv, ps, riid, ppv);
    if (SUCCEEDED(hr) && d) registrar_commit((ID3D12Device *)This, hp, d, ppv);
    return hr;
}

/* -- CreateHeap / CreateHeap1 -- */
static void registrar_heap(const D3D12_HEAP_DESC *hd) {
    int sys = hd->Properties.Type == D3D12_HEAP_TYPE_UPLOAD || hd->Properties.Type == D3D12_HEAP_TYPE_READBACK ||
              (hd->Properties.Type == D3D12_HEAP_TYPE_CUSTOM && hd->Properties.MemoryPoolPreference == D3D12_MEMORY_POOL_L0);
    add(sys ? &st_heap_sys : &st_heap_vram, (LONG64)hd->SizeInBytes);
    InterlockedAdd64(&tot_heap_bytes, (LONG64)hd->SizeInBytes);
    if (hd->SizeInBytes >= (UINT64)cfg.log_alocacao_mb << 20)
        logf_("alocacao grande: heap %s %.1f MB flags=0x%x", sys ? "sysmem" : "vram", hd->SizeInBytes / 1048576.0,
              hd->Flags);
}

typedef HRESULT(STDMETHODCALLTYPE *PFN_CH)(ID3D12Device *, const D3D12_HEAP_DESC *, REFIID, void **);
static PFN_CH o_CH;
static HRESULT STDMETHODCALLTYPE h_CH(ID3D12Device *This, const D3D12_HEAP_DESC *hd, REFIID riid, void **ppv) {
    HRESULT hr = o_CH(This, hd, riid, ppv);
    if (SUCCEEDED(hr) && hd) registrar_heap(hd);
    return hr;
}

typedef HRESULT(STDMETHODCALLTYPE *PFN_CH1)(ID3D12Device4 *, const D3D12_HEAP_DESC *, ID3D12ProtectedResourceSession *,
                                            REFIID, void **);
static PFN_CH1 o_CH1;
static HRESULT STDMETHODCALLTYPE h_CH1(ID3D12Device4 *This, const D3D12_HEAP_DESC *hd,
                                       ID3D12ProtectedResourceSession *ps, REFIID riid, void **ppv) {
    HRESULT hr = o_CH1(This, hd, ps, riid, ppv);
    if (SUCCEEDED(hr) && hd) registrar_heap(hd);
    return hr;
}

/* -- CreatePlacedResource: prioridade no heap que recebe RT/DS/UAV -- */
static void registrar_placed(ID3D12Device *dev, ID3D12Heap *heap, const D3D12_RESOURCE_DESC *d) {
    if (!cfg.prioridade_alta || !heap || !quer_prioridade(d)) return;
    D3D12_HEAP_DESC hd = ID3D12Heap_GetDesc(heap);
    if (hd.Properties.Type != D3D12_HEAP_TYPE_DEFAULT) return;
    if (heap_marcar(heap)) {
        set_high(dev, (ID3D12Pageable *)heap);
        add(&st_placed_prio, (LONG64)hd.SizeInBytes);
    }
}

typedef HRESULT(STDMETHODCALLTYPE *PFN_CPR)(ID3D12Device *, ID3D12Heap *, UINT64, const D3D12_RESOURCE_DESC *,
                                            D3D12_RESOURCE_STATES, const D3D12_CLEAR_VALUE *, REFIID, void **);
static PFN_CPR o_CPR;
static HRESULT STDMETHODCALLTYPE h_CPR(ID3D12Device *This, ID3D12Heap *heap, UINT64 off, const D3D12_RESOURCE_DESC *d,
                                       D3D12_RESOURCE_STATES s, const D3D12_CLEAR_VALUE *cv, REFIID riid, void **ppv) {
    HRESULT hr = o_CPR(This, heap, off, d, s, cv, riid, ppv);
    if (SUCCEEDED(hr) && d) registrar_placed(This, heap, d);
    return hr;
}

#ifdef __ID3D12Device8_INTERFACE_DEFINED__
/* D3D12_RESOURCE_DESC1 comeca com os mesmos campos de D3D12_RESOURCE_DESC. */
typedef HRESULT(STDMETHODCALLTYPE *PFN_CCR2)(ID3D12Device8 *, const D3D12_HEAP_PROPERTIES *, D3D12_HEAP_FLAGS,
                                             const D3D12_RESOURCE_DESC1 *, D3D12_RESOURCE_STATES,
                                             const D3D12_CLEAR_VALUE *, ID3D12ProtectedResourceSession *, REFIID,
                                             void **);
static PFN_CCR2 o_CCR2;
static HRESULT STDMETHODCALLTYPE h_CCR2(ID3D12Device8 *This, const D3D12_HEAP_PROPERTIES *hp, D3D12_HEAP_FLAGS hf,
                                        const D3D12_RESOURCE_DESC1 *d, D3D12_RESOURCE_STATES s,
                                        const D3D12_CLEAR_VALUE *cv, ID3D12ProtectedResourceSession *ps,
                                        REFIID riid, void **ppv) {
    HRESULT hr = o_CCR2(This, hp, hf, d, s, cv, ps, riid, ppv);
    if (SUCCEEDED(hr) && d) registrar_commit((ID3D12Device *)This, hp, (const D3D12_RESOURCE_DESC *)d, ppv);
    return hr;
}

typedef HRESULT(STDMETHODCALLTYPE *PFN_CPR1)(ID3D12Device8 *, ID3D12Heap *, UINT64, const D3D12_RESOURCE_DESC1 *,
                                             D3D12_RESOURCE_STATES, const D3D12_CLEAR_VALUE *, REFIID, void **);
static PFN_CPR1 o_CPR1;
static HRESULT STDMETHODCALLTYPE h_CPR1(ID3D12Device8 *This, ID3D12Heap *heap, UINT64 off,
                                        const D3D12_RESOURCE_DESC1 *d, D3D12_RESOURCE_STATES s,
                                        const D3D12_CLEAR_VALUE *cv, REFIID riid, void **ppv) {
    HRESULT hr = o_CPR1(This, heap, off, d, s, cv, riid, ppv);
    if (SUCCEEDED(hr) && d) registrar_placed((ID3D12Device *)This, heap, (const D3D12_RESOURCE_DESC *)d);
    return hr;
}
#endif

/* -- PSOs -- */
static void registrar_pso(const char *tipo, double t0) {
    double ms = now_ms() - t0;
    LONG64 us = (LONG64)(ms * 1000.0);
    add(&st_pso, 0);
    InterlockedAdd64(&st_pso_us.bytes, us);
    InterlockedIncrement64(&tot_pso);
    max64(&pso_max_us, us);
    if (ms >= cfg.limite_pso_ms) logf_("PSO lento: %s %.1f ms (thread %lu)", tipo, ms, GetCurrentThreadId());
}

typedef HRESULT(STDMETHODCALLTYPE *PFN_GPS)(ID3D12Device *, const D3D12_GRAPHICS_PIPELINE_STATE_DESC *, REFIID, void **);
static PFN_GPS o_GPS;
static HRESULT STDMETHODCALLTYPE h_GPS(ID3D12Device *This, const D3D12_GRAPHICS_PIPELINE_STATE_DESC *d, REFIID riid,
                                       void **ppv) {
    double t0 = now_ms();
    HRESULT hr = o_GPS(This, d, riid, ppv);
    if (ppv) registrar_pso("graphics", t0);
    return hr;
}

typedef HRESULT(STDMETHODCALLTYPE *PFN_CPS)(ID3D12Device *, const D3D12_COMPUTE_PIPELINE_STATE_DESC *, REFIID, void **);
static PFN_CPS o_CPS;
static HRESULT STDMETHODCALLTYPE h_CPS(ID3D12Device *This, const D3D12_COMPUTE_PIPELINE_STATE_DESC *d, REFIID riid,
                                       void **ppv) {
    double t0 = now_ms();
    HRESULT hr = o_CPS(This, d, riid, ppv);
    if (ppv) registrar_pso("compute", t0);
    return hr;
}

typedef HRESULT(STDMETHODCALLTYPE *PFN_PS)(ID3D12Device2 *, const D3D12_PIPELINE_STATE_STREAM_DESC *, REFIID, void **);
static PFN_PS o_PS;
static HRESULT STDMETHODCALLTYPE h_PS(ID3D12Device2 *This, const D3D12_PIPELINE_STATE_STREAM_DESC *d, REFIID riid,
                                      void **ppv) {
    double t0 = now_ms();
    HRESULT hr = o_PS(This, d, riid, ppv);
    if (ppv) registrar_pso("stream", t0);
    return hr;
}

/* -- PSO library do jogo (psolibs): acerto = PSO pronto, erro = vai compilar -- */
typedef HRESULT(STDMETHODCALLTYPE *PFN_LGP)(ID3D12PipelineLibrary *, LPCWSTR, const D3D12_GRAPHICS_PIPELINE_STATE_DESC *,
                                            REFIID, void **);
typedef HRESULT(STDMETHODCALLTYPE *PFN_LCP)(ID3D12PipelineLibrary *, LPCWSTR, const D3D12_COMPUTE_PIPELINE_STATE_DESC *,
                                            REFIID, void **);
typedef HRESULT(STDMETHODCALLTYPE *PFN_LP)(ID3D12PipelineLibrary1 *, LPCWSTR, const D3D12_PIPELINE_STATE_STREAM_DESC *,
                                           REFIID, void **);
typedef HRESULT(STDMETHODCALLTYPE *PFN_SP)(ID3D12PipelineLibrary *, LPCWSTR, ID3D12PipelineState *);
static PFN_LGP o_LGP;
static PFN_LCP o_LCP;
static PFN_LP o_LP;
static PFN_SP o_SP;

static void registrar_lib(HRESULT hr) { add(SUCCEEDED(hr) ? &st_lib_hit : &st_lib_miss, 0); }

static HRESULT STDMETHODCALLTYPE h_LGP(ID3D12PipelineLibrary *This, LPCWSTR n, const D3D12_GRAPHICS_PIPELINE_STATE_DESC *d,
                                       REFIID riid, void **ppv) {
    HRESULT hr = o_LGP(This, n, d, riid, ppv);
    registrar_lib(hr);
    return hr;
}
static HRESULT STDMETHODCALLTYPE h_LCP(ID3D12PipelineLibrary *This, LPCWSTR n, const D3D12_COMPUTE_PIPELINE_STATE_DESC *d,
                                       REFIID riid, void **ppv) {
    HRESULT hr = o_LCP(This, n, d, riid, ppv);
    registrar_lib(hr);
    return hr;
}
static HRESULT STDMETHODCALLTYPE h_LP(ID3D12PipelineLibrary1 *This, LPCWSTR n, const D3D12_PIPELINE_STATE_STREAM_DESC *d,
                                      REFIID riid, void **ppv) {
    HRESULT hr = o_LP(This, n, d, riid, ppv);
    registrar_lib(hr);
    return hr;
}
static HRESULT STDMETHODCALLTYPE h_SP(ID3D12PipelineLibrary *This, LPCWSTR n, ID3D12PipelineState *ps) {
    HRESULT hr = o_SP(This, n, ps);
    if (SUCCEEDED(hr)) add(&st_lib_store, 0);
    return hr;
}

typedef HRESULT(STDMETHODCALLTYPE *PFN_CPL)(ID3D12Device1 *, const void *, SIZE_T, REFIID, void **);
static PFN_CPL o_CPL;
static HRESULT STDMETHODCALLTYPE h_CPL(ID3D12Device1 *This, const void *blob, SIZE_T len, REFIID riid, void **ppv) {
    HRESULT hr = o_CPL(This, blob, len, riid, ppv);
    logf_("CreatePipelineLibrary: %.1f MB -> hr=0x%08lx", len / 1048576.0, (unsigned long)hr);
    if (SUCCEEDED(hr) && ppv && *ppv && cfg.log_pso) {
        void **vt = *(void ***)*ppv;
        patch(vt, VIDX(ID3D12PipelineLibrary, LoadGraphicsPipeline), (void *)h_LGP, (void **)&o_LGP);
        patch(vt, VIDX(ID3D12PipelineLibrary, LoadComputePipeline), (void *)h_LCP, (void **)&o_LCP);
        patch(vt, VIDX(ID3D12PipelineLibrary, StorePipeline), (void *)h_SP, (void **)&o_SP);
        ID3D12PipelineLibrary1 *l1;
        if (SUCCEEDED(IUnknown_QueryInterface((IUnknown *)*ppv, &IID_ID3D12PipelineLibrary1, (void **)&l1))) {
            patch(vt, VIDX(ID3D12PipelineLibrary1, LoadPipeline), (void *)h_LP, (void **)&o_LP);
            IUnknown_Release((IUnknown *)l1);
        }
    }
    return hr;
}

/* ------------------------------------------------------------------ */
/* Thread de monitoramento: orcamento DXGI + estatisticas do intervalo  */
/* ------------------------------------------------------------------ */
static IDXGIAdapter3 *g_adapter;

static LONG64 pegar(volatile LONG64 *v) { return InterlockedExchange64(v, 0); }

static DWORD WINAPI monitor(LPVOID unused) {
    (void)unused;
    for (;;) {
        Sleep((DWORD)cfg.intervalo_ms);
        char linha[900];
        int n = 0;
        if (g_adapter) {
            DXGI_QUERY_VIDEO_MEMORY_INFO l = {0}, nl = {0};
            IDXGIAdapter3_QueryVideoMemoryInfo(g_adapter, 0, DXGI_MEMORY_SEGMENT_GROUP_LOCAL, &l);
            IDXGIAdapter3_QueryVideoMemoryInfo(g_adapter, 0, DXGI_MEMORY_SEGMENT_GROUP_NON_LOCAL, &nl);
            n += snprintf(linha + n, sizeof linha - n,
                          "VRAM uso %5.0f / orcamento %5.0f MB (%3.0f%%) | RAM-GPU uso %5.0f / orc %5.0f MB",
                          l.CurrentUsage / 1048576.0, l.Budget / 1048576.0,
                          l.Budget ? 100.0 * l.CurrentUsage / l.Budget : 0.0, nl.CurrentUsage / 1048576.0,
                          nl.Budget / 1048576.0);
        }
        LONG64 cn = 0, cb = 0;
        char cats[300];
        int cl = 0;
        cats[0] = 0;
        for (int i = 0; i < C_COUNT; i++) {
            LONG64 k = pegar(&st_commit[i].n), b = pegar(&st_commit[i].bytes);
            cn += k;
            cb += b;
            if (k && cl < (int)sizeof cats - 40)
                cl += snprintf(cats + cl, sizeof cats - cl, " %s:%lld/%.0fMB", cat_nome[i], k, b / 1048576.0);
        }
        LONG64 hv = pegar(&st_heap_vram.n), hvb = pegar(&st_heap_vram.bytes);
        LONG64 hs = pegar(&st_heap_sys.n), hsb = pegar(&st_heap_sys.bytes);
        LONG64 pp = pegar(&st_placed_prio.n), ppb = pegar(&st_placed_prio.bytes);
        LONG64 ps = pegar(&st_pso.n), psu = pegar(&st_pso_us.bytes), pmax = pegar(&pso_max_us);
        LONG64 lh = pegar(&st_lib_hit.n), lm = pegar(&st_lib_miss.n), ls = pegar(&st_lib_store.n);
        if (cn || hv || hs)
            n += snprintf(linha + n, sizeof linha - n, " | novos: committed %lld (%.0f MB)%s heaps vram %lld (%.0f MB) sys %lld (%.0f MB)",
                          cn, cb / 1048576.0, cats, hv, hvb / 1048576.0, hs, hsb / 1048576.0);
        if (pp) n += snprintf(linha + n, sizeof linha - n, " | heaps prio alta %lld (%.0f MB)", pp, ppb / 1048576.0);
        if (ps)
            n += snprintf(linha + n, sizeof linha - n, " | PSO criados %lld (%.1f ms total, max %.1f ms)", ps,
                          psu / 1000.0, pmax / 1000.0);
        if (lh || lm || ls) n += snprintf(linha + n, sizeof linha - n, " | psolib acerto %lld erro %lld gravados %lld", lh, lm, ls);
        logf_("%s", linha);
        FlushFileBuffers(g_log);
    }
    return 0;
}

static void iniciar_monitor(ID3D12Device *dev) {
    LUID luid = ID3D12Device_GetAdapterLuid(dev);
    IDXGIFactory4 *f;
    if (SUCCEEDED(CreateDXGIFactory1(&IID_IDXGIFactory4, (void **)&f))) {
        if (SUCCEEDED(IDXGIFactory4_EnumAdapterByLuid(f, luid, &IID_IDXGIAdapter3, (void **)&g_adapter))) {
            DXGI_ADAPTER_DESC2 ad;
            if (SUCCEEDED(IDXGIAdapter3_GetDesc2(g_adapter, &ad)))
                logf_("adaptador: %ls, VRAM dedicada %.0f MB, compartilhada %.0f MB", ad.Description,
                      ad.DedicatedVideoMemory / 1048576.0, ad.SharedSystemMemory / 1048576.0);
        }
        IDXGIFactory4_Release(f);
    }
    CloseHandle(CreateThread(NULL, 0, monitor, NULL, 0, NULL));
}

/* ------------------------------------------------------------------ */
/* D3D12CreateDevice                                                    */
/* ------------------------------------------------------------------ */
static void instalar_hooks(ID3D12Device *dev) {
    void **vt = *(void ***)dev;
    if (g_dev_vtbl) {
        if (vt != g_dev_vtbl) logf_("aviso: segundo device com vtable diferente; hooks so no primeiro");
        return;
    }
    g_dev_vtbl = vt;

    patch(vt, VIDX(ID3D12Device, CreateCommittedResource), (void *)h_CCR, (void **)&o_CCR);
    patch(vt, VIDX(ID3D12Device, CreateHeap), (void *)h_CH, (void **)&o_CH);
    patch(vt, VIDX(ID3D12Device, CreatePlacedResource), (void *)h_CPR, (void **)&o_CPR);
    if (cfg.log_pso) {
        patch(vt, VIDX(ID3D12Device, CreateGraphicsPipelineState), (void *)h_GPS, (void **)&o_GPS);
        patch(vt, VIDX(ID3D12Device, CreateComputePipelineState), (void *)h_CPS, (void **)&o_CPS);
    }

    IUnknown *q;
    const char *versoes = "Device";
    if (SUCCEEDED(ID3D12Device_QueryInterface(dev, &IID_ID3D12Device1, (void **)&q))) {
        g_has_dev1 = 1;
        versoes = "Device1";
        patch(vt, VIDX(ID3D12Device1, CreatePipelineLibrary), (void *)h_CPL, (void **)&o_CPL);
        IUnknown_Release(q);
    }
    if (cfg.log_pso && SUCCEEDED(ID3D12Device_QueryInterface(dev, &IID_ID3D12Device2, (void **)&q))) {
        versoes = "Device2";
        patch(vt, VIDX(ID3D12Device2, CreatePipelineState), (void *)h_PS, (void **)&o_PS);
        IUnknown_Release(q);
    }
    if (SUCCEEDED(ID3D12Device_QueryInterface(dev, &IID_ID3D12Device4, (void **)&q))) {
        versoes = "Device4";
        patch(vt, VIDX(ID3D12Device4, CreateCommittedResource1), (void *)h_CCR1, (void **)&o_CCR1);
        patch(vt, VIDX(ID3D12Device4, CreateHeap1), (void *)h_CH1, (void **)&o_CH1);
        IUnknown_Release(q);
    }
#ifdef __ID3D12Device8_INTERFACE_DEFINED__
    if (SUCCEEDED(ID3D12Device_QueryInterface(dev, &IID_ID3D12Device8, (void **)&q))) {
        versoes = "Device8";
        patch(vt, VIDX(ID3D12Device8, CreateCommittedResource2), (void *)h_CCR2, (void **)&o_CCR2);
        patch(vt, VIDX(ID3D12Device8, CreatePlacedResource1), (void *)h_CPR1, (void **)&o_CPR1);
        IUnknown_Release(q);
    }
#endif
    logf_("hooks instalados (interface mais alta: %s). Prioridade alta RT/DS/UAV: %s. Medir PSO: %s", versoes,
          cfg.prioridade_alta ? "SIM" : "nao", cfg.log_pso ? "SIM" : "nao");
    iniciar_monitor(dev);
}

HRESULT WINAPI hk_D3D12CreateDevice(IUnknown *adapter, D3D_FEATURE_LEVEL fl, REFIID riid,
                                                           void **ppDevice) {
    HRESULT hr = real_D3D12CreateDevice(adapter, fl, riid, ppDevice);
    logf_("D3D12CreateDevice(nivel 0x%x) -> 0x%08lx", fl, (unsigned long)hr);
    if (SUCCEEDED(hr) && ppDevice && *ppDevice) {
        ID3D12Device *dev;
        if (SUCCEEDED(IUnknown_QueryInterface((IUnknown *)*ppDevice, &IID_ID3D12Device, (void **)&dev))) {
            instalar_hooks(dev);
            ID3D12Device_Release(dev);
        }
    }
    return hr;
}

/* Marcador para os scripts de instalacao reconhecerem este DLL. */
__declspec(dllexport) const char *TlouFixVersion(void) { return TLOU_FIX_VERSION; }

/* ------------------------------------------------------------------ */
/* Log de DLLs carregadas: mostra no tlou-fix.log tudo que entra no processo depois do
 * proxy (overlays, OptiScaler, FidelityFX...). Ajuda a achar quem causou um crash. */
typedef struct {
    ULONG Flags;
    const UNICODE_STRING *FullDllName;
    const UNICODE_STRING *BaseDllName;
    PVOID DllBase;
    ULONG SizeOfImage;
} LDR_NOTIF_DATA;
typedef VOID(CALLBACK *PFN_LdrNotif)(ULONG, const LDR_NOTIF_DATA *, PVOID);
typedef LONG(NTAPI *PFN_LdrRegisterDllNotification)(ULONG, PFN_LdrNotif, PVOID, PVOID *);
static void *g_ldr_cookie;

static VOID CALLBACK ao_carregar_dll(ULONG motivo, const LDR_NOTIF_DATA *d, PVOID ctx) {
    (void)ctx;
    if (motivo != 1 || !d || !d->FullDllName) return; /* 1 = LDR_DLL_NOTIFICATION_REASON_LOADED */
    logf_("dll carregada: %.*ls", (int)(d->FullDllName->Length / sizeof(wchar_t)), d->FullDllName->Buffer);
}

static void instalar_log_dlls(void) {
    PFN_LdrRegisterDllNotification reg =
        (PFN_LdrRegisterDllNotification)(void *)GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "LdrRegisterDllNotification");
    if (reg) reg(0, ao_carregar_dll, NULL, &g_ldr_cookie);
}

/* ------------------------------------------------------------------ */
BOOL WINAPI DllMain(HINSTANCE inst, DWORD reason, LPVOID reserved) {
    (void)reserved;
    if (reason != DLL_PROCESS_ATTACH) return TRUE;
    DisableThreadLibraryCalls(inst);
    QueryPerformanceFrequency(&g_qpf);
    QueryPerformanceCounter(&g_qpc0);
    InitializeCriticalSection(&g_log_cs);

    GetModuleFileNameW(inst, g_dir, MAX_PATH);
    wchar_t *barra = wcsrchr(g_dir, L'\\');
    if (barra) *barra = 0;
    load_config();

    wchar_t caminho[MAX_PATH];
    swprintf(caminho, MAX_PATH, L"%ls\\tlou-fix.log", g_dir);
    g_log = CreateFileW(caminho, GENERIC_WRITE, FILE_SHARE_READ, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);

    instalar_log_dlls();
    GetSystemDirectoryW(caminho, MAX_PATH);
    wcscat(caminho, L"\\d3d12.dll");
    g_real = LoadLibraryExW(caminho, NULL, LOAD_WITH_ALTERED_SEARCH_PATH);
    if (!g_real) {
        logf_("ERRO: nao consegui carregar %ls (erro %lu)", caminho, GetLastError());
        return FALSE;
    }
    int faltando = 0;
#define RESOLVE(n)                                              \
    p_##n = (void *)GetProcAddress(g_real, #n);                 \
    if (!p_##n) { p_##n = (void *)nao_implementado; faltando++; }
    FORWARDED(RESOLVE)
    real_D3D12CreateDevice = (PFN_CreateDevice)GetProcAddress(g_real, "D3D12CreateDevice");
    logf_("tlou-fix %s carregado (%ls), %d exports sem equivalente", TLOU_FIX_VERSION, caminho, faltando);
    logf_("config: IntervaloLogMs=%d PrioridadeAltaRenderTargets=%d MedirPso=%d LogPsoAcimaMs=%d LogAlocacaoAcimaMB=%d",
          cfg.intervalo_ms, cfg.prioridade_alta, cfg.log_pso, cfg.limite_pso_ms, cfg.log_alocacao_mb);
    return TRUE;
}
