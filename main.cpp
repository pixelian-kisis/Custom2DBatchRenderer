#include <windows.h>
#include <d3d11.h>
#include <dxgi.h>
#include <d3dcompiler.h>
#include <vector>
#include <cmath>
#include <random>
#include <cstdint>
#include <algorithm>
#include "MemoryPool.h"

// ImGui
#include "imgui.h"
#include "imgui_impl_win32.h"
#include "imgui_impl_dx11.h"

#define STB_IMAGE_IMPLEMENTATION
#include "stb_image.h"

#pragma comment(lib, "d3d11.lib")
#pragma comment(lib, "dxgi.lib")
#pragma comment(lib, "d3dcompiler.lib")

extern IMGUI_IMPL_API LRESULT ImGui_ImplWin32_WndProcHandler(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam);

const int WINDOW_WIDTH = 1280;
const int WINDOW_HEIGHT = 720;
const int MAX_SPRITES = 60000;
const int MAX_VERTICES = MAX_SPRITES * 4;
const int MAX_INDICES = MAX_SPRITES * 6;

// DirectX 11 인터페이스
IDXGISwapChain* g_SwapChain = nullptr;
ID3D11Device* g_Device = nullptr;
ID3D11DeviceContext* g_DeviceContext = nullptr;
ID3D11RenderTargetView* g_RenderTargetView = nullptr;

ID3D11VertexShader* g_VertexShader = nullptr;
ID3D11PixelShader* g_PixelShader = nullptr;
ID3D11InputLayout* g_InputLayout = nullptr;
ID3D11Buffer* g_VertexBuffer = nullptr;
ID3D11Buffer* g_IndexBuffer = nullptr;
ID3D11Buffer* g_ConstantBuffer = nullptr;

ID3D11ShaderResourceView* g_TextureBeeSRV = nullptr;
ID3D11ShaderResourceView* g_TextureHiveSRV = nullptr;
ID3D11SamplerState* g_SamplerLinear = nullptr;
ID3D11BlendState* g_BlendState = nullptr;

struct Vertex {
    float x, y, z;
    float r, g, b, a;
    float u, v;
};

struct ScreenConstantBuffer {
    float screenWidth;
    float screenHeight;
    float padding[2];
};

struct Bullet {
    float x, y;
    float vx, vy;
    float sizeX, sizeY;
    float life;
    float maxLife;
    float animTimer;
    int   currentFrame;
    float cosAngle;
    float sinAngle;

    Bullet(float startX, float startY, float velX, float velY, float maxL)
        : x(startX), y(startY), vx(velX), vy(velY), sizeX(24.0f), sizeY(24.0f),
        life(0.0f), maxLife(maxL), animTimer(0.0f), currentFrame(0) {
        float angle = std::atan2(vy, vx);
        cosAngle = std::cos(angle);
        sinAngle = std::sin(angle);
    }
};

CustomMemoryPool<Bullet, MAX_SPRITES> g_BulletPool;
std::vector<Bullet*> g_ActiveBullets;
std::vector<Vertex> g_BatchVertices;
std::vector<Vertex> g_HiveVertices;

// 벤치마크 & UI 파라미터
bool  g_EnableBatching = true;
int   g_TargetSpriteCount = 20000;
int   g_LastDrawCallCount = 0;
float g_CpuUpdateTimeMs = 0.0f;
float g_GpuRenderTimeMs = 0.0f;

// 2초 시간 윈도우 히스토그램 및 1초 주기 평균 계산
const int   GRAPH_SAMPLES = 100;
const float SAMPLE_INTERVAL = 0.02f; // 20ms
float g_FrameTimeHistory[GRAPH_SAMPLES] = {};
float g_FpsHistory[GRAPH_SAMPLES] = {};
int   g_HistoryOffset = 0;
float g_SampleAccumulator = 0.0f;

float g_AvgTimer = 0.0f;
float g_AvgFrameTime = 0.0f;
float g_AvgFps = 0.0f;

void CleanupDevice() {
    ImGui_ImplDX11_Shutdown();
    ImGui_ImplWin32_Shutdown();
    ImGui::DestroyContext();

    if (g_ConstantBuffer) { g_ConstantBuffer->Release(); g_ConstantBuffer = nullptr; }
    if (g_BlendState) { g_BlendState->Release(); g_BlendState = nullptr; }
    if (g_SamplerLinear) { g_SamplerLinear->Release(); g_SamplerLinear = nullptr; }
    if (g_TextureBeeSRV) { g_TextureBeeSRV->Release(); g_TextureBeeSRV = nullptr; }
    if (g_TextureHiveSRV) { g_TextureHiveSRV->Release(); g_TextureHiveSRV = nullptr; }
    if (g_IndexBuffer) { g_IndexBuffer->Release(); g_IndexBuffer = nullptr; }
    if (g_VertexBuffer) { g_VertexBuffer->Release(); g_VertexBuffer = nullptr; }
    if (g_InputLayout) { g_InputLayout->Release(); g_InputLayout = nullptr; }
    if (g_PixelShader) { g_PixelShader->Release(); g_PixelShader = nullptr; }
    if (g_VertexShader) { g_VertexShader->Release(); g_VertexShader = nullptr; }
    if (g_RenderTargetView) { g_RenderTargetView->Release(); g_RenderTargetView = nullptr; }
    if (g_SwapChain) { g_SwapChain->Release(); g_SwapChain = nullptr; }
    if (g_DeviceContext) { g_DeviceContext->Release(); g_DeviceContext = nullptr; }
    if (g_Device) { g_Device->Release(); g_Device = nullptr; }
}

bool LoadTextureFromFile(const char* filename, ID3D11ShaderResourceView** outSRV) {
    int width, height, channels;
    unsigned char* data = stbi_load(filename, &width, &height, &channels, 4);
    if (!data) return false;

    D3D11_TEXTURE2D_DESC desc = {};
    desc.Width = width;
    desc.Height = height;
    desc.MipLevels = 1;
    desc.ArraySize = 1;
    desc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    desc.SampleDesc.Count = 1;
    desc.Usage = D3D11_USAGE_DEFAULT;
    desc.BindFlags = D3D11_BIND_SHADER_RESOURCE;

    D3D11_SUBRESOURCE_DATA initData = {};
    initData.pSysMem = data;
    initData.SysMemPitch = width * 4;

    ID3D11Texture2D* pTexture = nullptr;
    HRESULT hr = g_Device->CreateTexture2D(&desc, &initData, &pTexture);
    stbi_image_free(data);
    if (FAILED(hr)) return false;

    D3D11_SHADER_RESOURCE_VIEW_DESC srvDesc = {};
    srvDesc.Format = desc.Format;
    srvDesc.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D;
    srvDesc.Texture2D.MipLevels = 1;

    hr = g_Device->CreateShaderResourceView(pTexture, &srvDesc, outSRV);
    pTexture->Release();
    return SUCCEEDED(hr);
}

bool InitPipeline(HWND hWnd) {
    ID3DBlob* vsBlob = nullptr;
    ID3DBlob* psBlob = nullptr;
    ID3DBlob* errorBlob = nullptr;

    HRESULT hr = D3DCompileFromFile(L"Shader.hlsl", nullptr, nullptr, "VSMain", "vs_4_0", 0, 0, &vsBlob, &errorBlob);
    if (FAILED(hr)) return false;

    hr = D3DCompileFromFile(L"Shader.hlsl", nullptr, nullptr, "PSMain", "ps_4_0", 0, 0, &psBlob, &errorBlob);
    if (FAILED(hr)) { vsBlob->Release(); return false; }

    g_Device->CreateVertexShader(vsBlob->GetBufferPointer(), vsBlob->GetBufferSize(), nullptr, &g_VertexShader);
    g_Device->CreatePixelShader(psBlob->GetBufferPointer(), psBlob->GetBufferSize(), nullptr, &g_PixelShader);

    D3D11_INPUT_ELEMENT_DESC layoutDesc[] = {
        { "POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT,    0, 0,  D3D11_INPUT_PER_VERTEX_DATA, 0 },
        { "COLOR",    0, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, 12, D3D11_INPUT_PER_VERTEX_DATA, 0 },
        { "TEXCOORD", 0, DXGI_FORMAT_R32G32_FLOAT,       0, 28, D3D11_INPUT_PER_VERTEX_DATA, 0 },
    };
    g_Device->CreateInputLayout(layoutDesc, ARRAYSIZE(layoutDesc), vsBlob->GetBufferPointer(), vsBlob->GetBufferSize(), &g_InputLayout);
    vsBlob->Release();
    psBlob->Release();

    D3D11_BUFFER_DESC vbd = {};
    vbd.Usage = D3D11_USAGE_DYNAMIC;
    vbd.ByteWidth = sizeof(Vertex) * MAX_VERTICES;
    vbd.BindFlags = D3D11_BIND_VERTEX_BUFFER;
    vbd.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
    g_Device->CreateBuffer(&vbd, nullptr, &g_VertexBuffer);

    std::vector<uint32_t> indices(MAX_INDICES);
    for (int i = 0; i < MAX_SPRITES; ++i) {
        uint32_t vBase = static_cast<uint32_t>(i * 4);
        int iBase = i * 6;
        indices[iBase + 0] = vBase + 0;
        indices[iBase + 1] = vBase + 1;
        indices[iBase + 2] = vBase + 2;
        indices[iBase + 3] = vBase + 2;
        indices[iBase + 4] = vBase + 3;
        indices[iBase + 5] = vBase + 0;
    }

    D3D11_BUFFER_DESC ibd = {};
    ibd.Usage = D3D11_USAGE_DEFAULT;
    ibd.ByteWidth = sizeof(uint32_t) * MAX_INDICES;
    ibd.BindFlags = D3D11_BIND_INDEX_BUFFER;
    D3D11_SUBRESOURCE_DATA iInitData = {};
    iInitData.pSysMem = indices.data();
    g_Device->CreateBuffer(&ibd, &iInitData, &g_IndexBuffer);

    D3D11_BUFFER_DESC cbd = {};
    cbd.Usage = D3D11_USAGE_DEFAULT;
    cbd.ByteWidth = sizeof(ScreenConstantBuffer);
    cbd.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
    g_Device->CreateBuffer(&cbd, nullptr, &g_ConstantBuffer);

    D3D11_SAMPLER_DESC sampDesc = {};
    sampDesc.Filter = D3D11_FILTER_MIN_MAG_MIP_POINT;
    sampDesc.AddressU = D3D11_TEXTURE_ADDRESS_CLAMP;
    sampDesc.AddressV = D3D11_TEXTURE_ADDRESS_CLAMP;
    sampDesc.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
    g_Device->CreateSamplerState(&sampDesc, &g_SamplerLinear);

    D3D11_BLEND_DESC blendDesc = {};
    blendDesc.RenderTarget[0].BlendEnable = TRUE;
    blendDesc.RenderTarget[0].SrcBlend = D3D11_BLEND_SRC_ALPHA;
    blendDesc.RenderTarget[0].DestBlend = D3D11_BLEND_INV_SRC_ALPHA;
    blendDesc.RenderTarget[0].BlendOp = D3D11_BLEND_OP_ADD;
    blendDesc.RenderTarget[0].SrcBlendAlpha = D3D11_BLEND_ONE;
    blendDesc.RenderTarget[0].DestBlendAlpha = D3D11_BLEND_ZERO;
    blendDesc.RenderTarget[0].BlendOpAlpha = D3D11_BLEND_OP_ADD;
    blendDesc.RenderTarget[0].RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;
    g_Device->CreateBlendState(&blendDesc, &g_BlendState);

    LoadTextureFromFile("bee_sheet.png", &g_TextureBeeSRV);
    LoadTextureFromFile("hive.png", &g_TextureHiveSRV);

    g_ActiveBullets.reserve(MAX_SPRITES);
    g_BatchVertices.resize(MAX_VERTICES);

    float cx = WINDOW_WIDTH * 0.5f;
    float cy = WINDOW_HEIGHT * 0.5f;
    float hw = 32.0f;
    float hh = 36.0f;
    g_HiveVertices = {
        { cx - hw, cy - hh, 0.0f, 1.0f, 1.0f, 1.0f, 1.0f, 0.0f, 0.0f },
        { cx + hw, cy - hh, 0.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 0.0f },
        { cx + hw, cy + hh, 0.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f },
        { cx - hw, cy + hh, 0.0f, 1.0f, 1.0f, 1.0f, 1.0f, 0.0f, 1.0f }
    };

    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO(); (void)io;
    io.IniFilename = nullptr;

    ImFont* font = io.Fonts->AddFontFromFileTTF("C:\\Windows\\Fonts\\malgun.ttf", 17.0f, nullptr, io.Fonts->GetGlyphRangesKorean());
    if (!font) {
        io.Fonts->AddFontDefault();
    }

    ImGui::StyleColorsDark();
    ImGui_ImplWin32_Init(hWnd);
    ImGui_ImplDX11_Init(g_Device, g_DeviceContext);

    return true;
}

bool InitDirectX(HWND hWnd) {
    DXGI_SWAP_CHAIN_DESC scd = {};
    scd.BufferCount = 1;
    scd.BufferDesc.Width = WINDOW_WIDTH;
    scd.BufferDesc.Height = WINDOW_HEIGHT;
    scd.BufferDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    scd.BufferDesc.RefreshRate.Numerator = 60;
    scd.BufferDesc.RefreshRate.Denominator = 1;
    scd.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    scd.OutputWindow = hWnd;
    scd.SampleDesc.Count = 1;
    scd.SampleDesc.Quality = 0;
    scd.Windowed = TRUE;
    scd.SwapEffect = DXGI_SWAP_EFFECT_DISCARD;

    UINT createDeviceFlags = 0;
#if defined(_DEBUG)
    createDeviceFlags |= D3D11_CREATE_DEVICE_DEBUG;
#endif

    D3D_FEATURE_LEVEL featureLevel;
    const D3D_FEATURE_LEVEL featureLevelArray[2] = { D3D_FEATURE_LEVEL_11_0, D3D_FEATURE_LEVEL_10_0 };

    HRESULT hr = D3D11CreateDeviceAndSwapChain(
        nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr,
        createDeviceFlags, featureLevelArray, 2, D3D11_SDK_VERSION,
        &scd, &g_SwapChain, &g_Device, &featureLevel, &g_DeviceContext
    );
    if (FAILED(hr)) return false;

    ID3D11Texture2D* pBackBuffer = nullptr;
    hr = g_SwapChain->GetBuffer(0, __uuidof(ID3D11Texture2D), (LPVOID*)&pBackBuffer);
    if (FAILED(hr)) return false;

    hr = g_Device->CreateRenderTargetView(pBackBuffer, nullptr, &g_RenderTargetView);
    pBackBuffer->Release();
    if (FAILED(hr)) return false;

    g_DeviceContext->OMSetRenderTargets(1, &g_RenderTargetView, nullptr);

    D3D11_VIEWPORT vp = {};
    vp.Width = static_cast<FLOAT>(WINDOW_WIDTH);
    vp.Height = static_cast<FLOAT>(WINDOW_HEIGHT);
    vp.MinDepth = 0.0f;
    vp.MaxDepth = 1.0f;
    g_DeviceContext->RSSetViewports(1, &vp);

    return InitPipeline(hWnd);
}

LRESULT CALLBACK WndProc(HWND hWnd, UINT message, WPARAM wParam, LPARAM lParam) {
    if (ImGui_ImplWin32_WndProcHandler(hWnd, message, wParam, lParam))
        return true;

    switch (message) {
    case WM_DESTROY:
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProc(hWnd, message, wParam, lParam);
}

int WINAPI WinMain(HINSTANCE hInstance, HINSTANCE hPrevInstance, LPSTR lpCmdLine, int nCmdShow) {
    WNDCLASSEX wc = { sizeof(WNDCLASSEX), CS_CLASSDC, WndProc, 0L, 0L, hInstance, nullptr, nullptr, nullptr, nullptr, L"BatchRendererClass", nullptr };
    RegisterClassEx(&wc);

    RECT rc = { 0, 0, WINDOW_WIDTH, WINDOW_HEIGHT };
    AdjustWindowRect(&rc, WS_OVERLAPPEDWINDOW, FALSE);
    HWND hWnd = CreateWindow(L"BatchRendererClass", L"2D Batch Renderer & Profiler Tech Demo",
        WS_OVERLAPPEDWINDOW, 100, 100, rc.right - rc.left, rc.bottom - rc.top,
        nullptr, nullptr, hInstance, nullptr);

    if (!InitDirectX(hWnd)) {
        CleanupDevice();
        UnregisterClass(L"BatchRendererClass", wc.hInstance);
        return -1;
    }

    ShowWindow(hWnd, nCmdShow);
    UpdateWindow(hWnd);

    LARGE_INTEGER frequency, lastTime, curTime, tStart, tEnd;
    QueryPerformanceFrequency(&frequency);
    QueryPerformanceCounter(&lastTime);

    std::mt19937 rng(42);
    std::uniform_real_distribution<float> distAngle(0.0f, 6.2831853f);
    std::uniform_real_distribution<float> distSpeed(120.0f, 320.0f);
    std::uniform_real_distribution<float> distLife(2.0f, 4.5f);

    MSG msg = {};
    while (msg.message != WM_QUIT) {
        if (PeekMessage(&msg, nullptr, 0U, 0U, PM_REMOVE)) {
            TranslateMessage(&msg);
            DispatchMessage(&msg);
        }
        else {
            QueryPerformanceCounter(&curTime);
            float dt = static_cast<float>(curTime.QuadPart - lastTime.QuadPart) / frequency.QuadPart;
            lastTime = curTime;
            if (dt > 0.1f) dt = 0.1f;

            // 20ms 간격 링버퍼 샘플링
            g_SampleAccumulator += dt;
            float currentFrameTimeMs = dt * 1000.0f;
            float currentFps = (dt > 0.0f) ? (1.0f / dt) : 0.0f;

            while (g_SampleAccumulator >= SAMPLE_INTERVAL) {
                g_FrameTimeHistory[g_HistoryOffset] = currentFrameTimeMs;
                g_FpsHistory[g_HistoryOffset] = currentFps;
                g_HistoryOffset = (g_HistoryOffset + 1) % GRAPH_SAMPLES;
                g_SampleAccumulator -= SAMPLE_INTERVAL;
            }

            // 1.0초마다 최근 2초 버퍼 산술 평균 갱신
            g_AvgTimer += dt;
            if (g_AvgTimer >= 1.0f || g_AvgFps == 0.0f) {
                g_AvgTimer = 0.0f;
                float sumFt = 0.0f;
                float sumFps = 0.0f;
                for (int i = 0; i < GRAPH_SAMPLES; ++i) {
                    sumFt += g_FrameTimeHistory[i];
                    sumFps += g_FpsHistory[i];
                }
                g_AvgFrameTime = sumFt / static_cast<float>(GRAPH_SAMPLES);
                g_AvgFps = sumFps / static_cast<float>(GRAPH_SAMPLES);
            }

            ImGui_ImplDX11_NewFrame();
            ImGui_ImplWin32_NewFrame();
            ImGui::NewFrame();

            QueryPerformanceCounter(&tStart);

            // 1. 탄환 스폰
            int currentCount = static_cast<int>(g_ActiveBullets.size());
            if (currentCount < g_TargetSpriteCount) {
                int spawnCount = min(g_TargetSpriteCount - currentCount, static_cast<int>(20000 * dt) + 50);
                float centerX = WINDOW_WIDTH * 0.5f;
                float centerY = WINDOW_HEIGHT * 0.5f;

                for (int i = 0; i < spawnCount; ++i) {
                    float angle = distAngle(rng);
                    float speed = distSpeed(rng);
                    Bullet* newBullet = g_BulletPool.Allocate(centerX, centerY, std::cos(angle) * speed, std::sin(angle) * speed, distLife(rng));
                    if (newBullet) g_ActiveBullets.push_back(newBullet);
                }
            }
            else if (currentCount > g_TargetSpriteCount) {
                int removeCount = min(currentCount - g_TargetSpriteCount, 500);
                for (int i = 0; i < removeCount; ++i) {
                    g_BulletPool.Deallocate(g_ActiveBullets.back());
                    g_ActiveBullets.pop_back();
                }
            }

            // 2. 물리/방향 회전/UV 애니메이션 계산
            const float uFrameWidth = 1.0f / 3.0f;
            size_t activeCount = 0;

            for (size_t i = 0; i < g_ActiveBullets.size(); ) {
                Bullet* b = g_ActiveBullets[i];
                b->life += dt;

                if (b->life >= b->maxLife ||
                    b->x < -50 || b->x > WINDOW_WIDTH + 50 ||
                    b->y < -50 || b->y > WINDOW_HEIGHT + 50) {

                    g_BulletPool.Deallocate(b);
                    g_ActiveBullets[i] = g_ActiveBullets.back();
                    g_ActiveBullets.pop_back();
                    continue;
                }

                b->x += b->vx * dt;
                b->y += b->vy * dt;
                b->animTimer += dt * 14.0f;
                b->currentFrame = static_cast<int>(b->animTimer) % 3;

                float u0 = b->currentFrame * uFrameWidth;
                float u1 = u0 + uFrameWidth;

                // 2D 정점 회전
                float hw = b->sizeX * 0.5f;
                float hh = b->sizeY * 0.5f;
                float c = b->cosAngle;
                float s = b->sinAngle;

                float x0 = b->x + (-hw * c - -hh * s);
                float y0 = b->y + (-hw * s + -hh * c);
                float x1 = b->x + (hw * c - -hh * s);
                float y1 = b->y + (hw * s + -hh * c);
                float x2 = b->x + (hw * c - hh * s);
                float y2 = b->y + (hw * s + hh * c);
                float x3 = b->x + (-hw * c - hh * s);
                float y3 = b->y + (-hw * s + hh * c);

                size_t vIdx = activeCount * 4;
                g_BatchVertices[vIdx + 0] = { x0, y0, 0.0f, 1.0f, 1.0f, 1.0f, 1.0f, u0, 0.0f };
                g_BatchVertices[vIdx + 1] = { x1, y1, 0.0f, 1.0f, 1.0f, 1.0f, 1.0f, u1, 0.0f };
                g_BatchVertices[vIdx + 2] = { x2, y2, 0.0f, 1.0f, 1.0f, 1.0f, 1.0f, u1, 1.0f };
                g_BatchVertices[vIdx + 3] = { x3, y3, 0.0f, 1.0f, 1.0f, 1.0f, 1.0f, u0, 1.0f };

                activeCount++;
                i++;
            }

            QueryPerformanceCounter(&tEnd);
            g_CpuUpdateTimeMs = static_cast<float>(tEnd.QuadPart - tStart.QuadPart) * 1000.0f / frequency.QuadPart;

            // 3. GPU 렌더링
            QueryPerformanceCounter(&tStart);

            ScreenConstantBuffer scb = { (float)WINDOW_WIDTH, (float)WINDOW_HEIGHT, {0, 0} };
            g_DeviceContext->UpdateSubresource(g_ConstantBuffer, 0, nullptr, &scb, 0, 0);

            const float clearColor[4] = { 0.08f, 0.09f, 0.12f, 1.0f };
            g_DeviceContext->ClearRenderTargetView(g_RenderTargetView, clearColor);

            float blendFactor[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
            g_DeviceContext->OMSetBlendState(g_BlendState, blendFactor, 0xffffffff);

            UINT stride = sizeof(Vertex);
            UINT offset = 0;
            g_DeviceContext->IASetVertexBuffers(0, 1, &g_VertexBuffer, &stride, &offset);
            g_DeviceContext->IASetIndexBuffer(g_IndexBuffer, DXGI_FORMAT_R32_UINT, 0);
            g_DeviceContext->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
            g_DeviceContext->IASetInputLayout(g_InputLayout);

            g_DeviceContext->VSSetShader(g_VertexShader, nullptr, 0);
            g_DeviceContext->VSSetConstantBuffers(0, 1, &g_ConstantBuffer);
            g_DeviceContext->PSSetShader(g_PixelShader, nullptr, 0);
            g_DeviceContext->PSSetSamplers(0, 1, &g_SamplerLinear);

            int totalDrawCalls = 0;

            if (activeCount > 0) {
                D3D11_MAPPED_SUBRESOURCE mappedResource;
                HRESULT hr = g_DeviceContext->Map(g_VertexBuffer, 0, D3D11_MAP_WRITE_DISCARD, 0, &mappedResource);
                if (SUCCEEDED(hr)) {
                    memcpy(mappedResource.pData, g_BatchVertices.data(), sizeof(Vertex) * activeCount * 4);
                    g_DeviceContext->Unmap(g_VertexBuffer, 0);
                }

                g_DeviceContext->PSSetShaderResources(0, 1, &g_TextureBeeSRV);

                if (g_EnableBatching) {
                    g_DeviceContext->DrawIndexed(static_cast<UINT>(activeCount * 6), 0, 0);
                    totalDrawCalls += 1;
                }
                else {
                    for (size_t i = 0; i < activeCount; ++i) {
                        g_DeviceContext->DrawIndexed(6, static_cast<UINT>(i * 6), 0);
                    }
                    totalDrawCalls += static_cast<int>(activeCount);
                }
            }

            if (g_TextureHiveSRV) {
                D3D11_MAPPED_SUBRESOURCE mappedResource;
                HRESULT hr = g_DeviceContext->Map(g_VertexBuffer, 0, D3D11_MAP_WRITE_DISCARD, 0, &mappedResource);
                if (SUCCEEDED(hr)) {
                    memcpy(mappedResource.pData, g_HiveVertices.data(), sizeof(Vertex) * 4);
                    g_DeviceContext->Unmap(g_VertexBuffer, 0);
                }

                g_DeviceContext->PSSetShaderResources(0, 1, &g_TextureHiveSRV);
                g_DeviceContext->DrawIndexed(6, 0, 0);
                totalDrawCalls += 1;
            }

            g_LastDrawCallCount = totalDrawCalls;

            QueryPerformanceCounter(&tEnd);
            g_GpuRenderTimeMs = static_cast<float>(tEnd.QuadPart - tStart.QuadPart) * 1000.0f / frequency.QuadPart;

            // 4. ImGui Profiler Panel
            ImGui::SetNextWindowPos(ImVec2(16.0f, 16.0f), ImGuiCond_Always);
            ImGui::SetNextWindowSize(ImVec2(420.0f, 660.0f), ImGuiCond_Always);
            ImGui::Begin("2D Engine Realtime Profiler", nullptr, ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoCollapse);

            if (ImGui::BeginTabBar("ProfilerTabs")) {
                if (ImGui::BeginTabItem(reinterpret_cast<const char*>(u8"실시간 성능 분석"))) {
                    ImGui::Spacing();
                    ImGui::TextColored(ImVec4(0.2f, 1.0f, 0.4f, 1.0f), "Performance Metrics");
                    ImGui::Separator();
                    ImGui::Text("FPS: %.1f (%.3f ms/frame)", ImGui::GetIO().Framerate, 1000.0f / ImGui::GetIO().Framerate);
                    ImGui::Text("Draw Calls: %d", g_LastDrawCallCount);
                    ImGui::Text("Active Sprites: %d / %d", static_cast<int>(activeCount), MAX_SPRITES);
                    ImGui::Text("Memory Pool: %zu allocated", g_BulletPool.GetActiveCount());
                    ImGui::Text("CPU Update Time: %.3f ms", g_CpuUpdateTimeMs);
                    ImGui::Text("GPU Render Time: %.3f ms", g_GpuRenderTimeMs);

                    ImGui::Spacing();
                    ImGui::TextColored(ImVec4(0.4f, 0.8f, 1.0f, 1.0f), "Realtime Histograms (Last 2.0s Window)");
                    ImGui::Separator();

                    // 1. Frame Time: 그래프 위쪽에 텍스트 표기, 그래프 내부는 텍스트 없이 선만 렌더링
                    ImGui::Text("Frame Time : %.2f ms  |  2s Avg: %.2f ms", currentFrameTimeMs, g_AvgFrameTime);
                    ImGui::PlotLines("##FrameTime", g_FrameTimeHistory, GRAPH_SAMPLES, g_HistoryOffset, nullptr, 0.0f, 33.3f, ImVec2(0, 48.0f));

                    ImGui::Spacing();

                    // 2. FPS: 그래프 위쪽에 텍스트 표기, 그래프 내부는 텍스트 없이 선만 렌더링
                    ImGui::Text("FPS : %.0f FPS  |  2s Avg: %.0f FPS", currentFps, g_AvgFps);
                    ImGui::PlotLines("##FPS", g_FpsHistory, GRAPH_SAMPLES, g_HistoryOffset, nullptr, 0.0f, 1000.0f, ImVec2(0, 48.0f));

                    ImGui::Spacing();
                    ImGui::TextColored(ImVec4(1.0f, 0.8f, 0.2f, 1.0f), "Control Panel");
                    ImGui::Separator();
                    ImGui::Checkbox("Enable Dynamic Batching", &g_EnableBatching);
                    ImGui::SliderInt("Target Count", &g_TargetSpriteCount, 100, MAX_SPRITES);

                    if (ImGui::Button("Preset: 1,000", ImVec2(110, 24)))   g_TargetSpriteCount = 1000;
                    ImGui::SameLine();
                    if (ImGui::Button("Preset: 20,000", ImVec2(110, 24)))  g_TargetSpriteCount = 20000;
                    ImGui::SameLine();
                    if (ImGui::Button("Preset: 50,000", ImVec2(110, 24)))  g_TargetSpriteCount = 50000;

                    ImGui::EndTabItem();
                }

                if (ImGui::BeginTabItem(reinterpret_cast<const char*>(u8"사용 방법 안내"))) {
                    ImGui::Spacing();
                    ImGui::TextColored(ImVec4(1.0f, 0.8f, 0.2f, 1.0f), reinterpret_cast<const char*>(u8"◆ 벤치마크 테스트 가이드"));
                    ImGui::Separator();
                    ImGui::TextWrapped(reinterpret_cast<const char*>(u8"1. [Enable Dynamic Batching 체크박스]\n"
                        "- 체크 시: 모든 반복 오브젝트를 단일 Draw Call로 일괄 렌더링합니다.\n"
                        "- 체크 해제 시: 레거시 방식(개체당 1회 Draw Call)으로 렌더링하여 CPU-GPU 병목으로 인한 FPS 급락을 확인할 수 있습니다.\n\n"
                        "2. [Target Count 슬라이더 및 프리셋]\n"
                        "- 실시간으로 화면의 꿀벌 오브젝트 개수를 증감할 수 있습니다.\n\n"
                        "3. [Realtime Histograms]\n"
                        "- 최근 2초간의 프레임 타임(ms)과 FPS 추이를 기록하여 보여줍니다."));

                    ImGui::Spacing();
                    ImGui::TextColored(ImVec4(0.2f, 1.0f, 0.4f, 1.0f), reinterpret_cast<const char*>(u8"◆ 적용된 핵심 기술"));
                    ImGui::Separator();
                    ImGui::BulletText(reinterpret_cast<const char*>(u8"D3D11_MAP_WRITE_DISCARD 기반 동적 버퍼링"));
                    ImGui::BulletText(reinterpret_cast<const char*>(u8"Free-List O(1) 커스텀 메모리 풀"));
                    ImGui::BulletText(reinterpret_cast<const char*>(u8"스프라이트 아틀라스 다프레임 UV 실시간 슬라이싱"));
                    ImGui::BulletText(reinterpret_cast<const char*>(u8"32비트(uint32_t) 인덱스 버퍼 파이프라인"));

                    ImGui::Spacing();
                    ImGui::TextColored(ImVec4(0.4f, 0.8f, 1.0f, 1.0f), reinterpret_cast<const char*>(u8"◆ Developer Info"));
                    ImGui::Separator();
                    ImGui::Text(reinterpret_cast<const char*>(u8"Name : 홍철화 (Hong Cheol-hwa)"));
                    ImGui::Text(reinterpret_cast<const char*>(u8"Role : Game client Programmer / Tech lead"));
                    ImGui::Text(reinterpret_cast<const char*>(u8"Email: dbart0040@gmail.com"));

                    ImGui::Spacing();
                    if (ImGui::Button("GitHub", ImVec2(180, 26))) {
                        ShellExecuteA(nullptr, "open", "https://github.com/pixelian-kisis/Custom2DBatchRenderer", nullptr, nullptr, SW_SHOWNORMAL);
                    }
                    ImGui::SameLine();
                    if (ImGui::Button("LinkedIn", ImVec2(180, 26))) {
                        ShellExecuteA(nullptr, "open", "https://www.linkedin.com/in/%EC%B2%A0%ED%99%94-%ED%99%8D-56b51b195/", nullptr, nullptr, SW_SHOWNORMAL);
                    }

                    ImGui::EndTabItem();
                }
                ImGui::EndTabBar();
            }

            ImGui::End();

            ImGui::Render();
            ImGui_ImplDX11_RenderDrawData(ImGui::GetDrawData());

            g_SwapChain->Present(0, 0);
        }
    }

    for (Bullet* b : g_ActiveBullets) {
        g_BulletPool.Deallocate(b);
    }
    g_ActiveBullets.clear();

    CleanupDevice();
    UnregisterClass(L"BatchRendererClass", wc.hInstance);
    return 0;
}