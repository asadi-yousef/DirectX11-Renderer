// Graphics.cpp : DX11 Hello Triangle (Win32 + DXGI + D3D11)

#include "framework.h"
#include "Graphics.h"

#include <windows.h>
#include <dxgi.h>
#include <dxgi1_6.h>
#include <d3d11.h>
#include <d3dcompiler.h>
#include <iostream>
#include <vector>
#include <cmath>

#pragma comment(lib, "dxgi.lib")
#pragma comment(lib, "d3d11.lib")
#pragma comment(lib, "D3DCompiler.lib")

#define MAX_LOADSTRING 100

// Globals (Win32)
HINSTANCE hInst;
WCHAR szTitle[MAX_LOADSTRING];
WCHAR szWindowClass[MAX_LOADSTRING];

// Globals (D3D11 minimal)
static IDXGISwapChain* gSwapChain = nullptr;
static ID3D11Device* gDevice = nullptr;
static ID3D11DeviceContext* gCtx = nullptr;
static ID3D11RenderTargetView* gRTV = nullptr;
static ID3D11VertexShader* gVS = nullptr;
static ID3D11PixelShader* gPS = nullptr;
static ID3D11InputLayout* gInputLayout = nullptr;
static ID3D11Buffer* gVB = nullptr;

// Fwd decls
ATOM                MyRegisterClass(HINSTANCE);
BOOL                InitInstance(HINSTANCE, int);
LRESULT CALLBACK    WndProc(HWND, UINT, WPARAM, LPARAM);
INT_PTR CALLBACK    About(HWND, UINT, WPARAM, LPARAM);

static bool InitD3D(HWND hwnd);
static void CleanupD3D();
static void CreateBackbufferRTV();
static void DestroyBackbufferRTV();
static bool CreateTriangleResources();
static void Render(float t);

// Tiny HLSL (position + color)
static const char* gVS_HLSL = R"(
struct VSIn  { float3 pos : POSITION; float3 col : COLOR; };
struct VSOut { float4 pos : SV_Position; float3 col : COLOR; };
cbuffer CB : register(b0) { float angle; };
VSOut main(VSIn i) {
    float c = cos(angle), s = sin(angle);
    float2 r = mul(float2x2(c,-s,s,c), i.pos.xy);
    VSOut o;
    o.pos = float4(r.x, r.y, i.pos.z, 1.0);
    o.col = i.col;
    return o;
}
)";

static const char* gPS_HLSL = R"(
struct VSOut { float4 pos : SV_Position; float3 col : COLOR; };
float4 main(VSOut i) : SV_Target { return float4(i.col, 1.0); }
)";

static ID3D11Buffer* gCB = nullptr;


int APIENTRY wWinMain(HINSTANCE hInstance, HINSTANCE, LPWSTR, int nCmdShow)
{
    // Attach a console so std::wcout works (handy for debugging).
    AllocConsole();
    FILE* f;
    freopen_s(&f, "CONOUT$", "w", stdout);
    freopen_s(&f, "CONOUT$", "w", stderr);
    std::wcout << L"DX11 Hello Triangle\n";

    LoadStringW(hInstance, IDS_APP_TITLE, szTitle, MAX_LOADSTRING);
    LoadStringW(hInstance, IDC_GRAPHICS, szWindowClass, MAX_LOADSTRING);
    MyRegisterClass(hInstance);
    if (!InitInstance(hInstance, nCmdShow)) return FALSE;

    // Init D3D after window exists
    HWND hwnd = FindWindowW(szWindowClass, szTitle);
    if (!InitD3D(hwnd)) return FALSE;
    if (!CreateTriangleResources()) return FALSE;

    // Use a PeekMessage loop so we can render continuously
    HACCEL hAccel = LoadAccelerators(hInstance, MAKEINTRESOURCE(IDC_GRAPHICS));
    MSG msg = {};
    DWORD start = GetTickCount();

    for (;;)
    {
        if (PeekMessage(&msg, nullptr, 0, 0, PM_REMOVE))
        {
            if (msg.message == WM_QUIT) break;
            if (!TranslateAccelerator(msg.hwnd, hAccel, &msg)) {
                TranslateMessage(&msg);
                DispatchMessage(&msg);
            }
        }
        else
        {
            float t = (GetTickCount() - start) * 0.001f;
            Render(t);
        }
    }

    CleanupD3D();
    return (int)msg.wParam;
}

// ===== DX11 init / teardown =====

static bool InitD3D(HWND hwnd)
{
    // Swap chain desc (double-buffered; classic DISMISS model; flip model also OK)
    DXGI_SWAP_CHAIN_DESC scd = {};
    scd.BufferCount = 2;
    scd.BufferDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    scd.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    scd.OutputWindow = hwnd;
    scd.SampleDesc.Count = 1;
    scd.Windowed = TRUE;
    scd.SwapEffect = DXGI_SWAP_EFFECT_DISCARD; // You can use FLIP_DISCARD for modern flip model.

    UINT flags = 0;
#if defined(_DEBUG)
    flags |= D3D11_CREATE_DEVICE_DEBUG;
#endif
    D3D_FEATURE_LEVEL req[] = {
        D3D_FEATURE_LEVEL_11_1, D3D_FEATURE_LEVEL_11_0,
        D3D_FEATURE_LEVEL_10_1, D3D_FEATURE_LEVEL_10_0
    };
    D3D_FEATURE_LEVEL got = {};

    // Easiest path: device + swap chain in one call.
    HRESULT hr = D3D11CreateDeviceAndSwapChain(
        nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, flags,
        req, _countof(req), D3D11_SDK_VERSION,
        &scd, &gSwapChain, &gDevice, &got, &gCtx);
    if (FAILED(hr)) { std::wcout << L"D3D11CreateDeviceAndSwapChain failed\n"; return false; }

    CreateBackbufferRTV();
    // Viewport
    RECT rc; GetClientRect(hwnd, &rc);
    D3D11_VIEWPORT vp{};
    vp.TopLeftX = 0; vp.TopLeftY = 0;
    vp.Width = float(rc.right - rc.left);
    vp.Height = float(rc.bottom - rc.top);
    vp.MinDepth = 0; vp.MaxDepth = 1;
    gCtx->RSSetViewports(1, &vp);

    return true;
}

static void CreateBackbufferRTV()
{
    ID3D11Texture2D* back = nullptr;
    gSwapChain->GetBuffer(0, __uuidof(ID3D11Texture2D), (void**)&back);
    gDevice->CreateRenderTargetView(back, nullptr, &gRTV);
    back->Release();
}

static void DestroyBackbufferRTV()
{
    if (gRTV) { gRTV->Release(); gRTV = nullptr; }
}

static void CleanupD3D()
{
    DestroyBackbufferRTV();
    if (gVB) gVB->Release();
    if (gInputLayout) gInputLayout->Release();
    if (gVS) gVS->Release();
    if (gPS) gPS->Release();
    if (gSwapChain) gSwapChain->Release();
    if (gCtx) { gCtx->ClearState(); gCtx->Release(); }
    if (gDevice) gDevice->Release();
    if (gCB) { gCB->Release(); gCB = nullptr; }
}

// ===== Triangle resources (VB, shaders, input layout) =====

struct Vtx { float x, y, z; float r, g, b; };

static bool CreateTriangleResources()
{
    // Vertex buffer (IA stage reads these vertices) 
    Vtx tri[3] = {
        {  0.0f,  0.5f, 0.0f,   1,0,0 }, // top red
        {  0.5f, -0.5f, 0.0f,   0,1,0 }, // right green
        { -0.5f, -0.5f, 0.0f,   0,0,1 }  // left blue
    };
    D3D11_BUFFER_DESC bd{};
    bd.Usage = D3D11_USAGE_DEFAULT;
    bd.ByteWidth = UINT(sizeof(tri));
    bd.BindFlags = D3D11_BIND_VERTEX_BUFFER;
    D3D11_SUBRESOURCE_DATA init{};
    init.pSysMem = tri;
    if (FAILED(gDevice->CreateBuffer(&bd, &init, &gVB))) return false;

    // Compile shaders from in-memory strings
    ID3DBlob* vsBlob = nullptr;
    ID3DBlob* psBlob = nullptr;
    ID3DBlob* err = nullptr;

    if (FAILED(D3DCompile(gVS_HLSL, strlen(gVS_HLSL), nullptr, nullptr, nullptr,
        "main", "vs_5_0", 0, 0, &vsBlob, &err))) {
        if (err) { std::cout << (char*)err->GetBufferPointer() << std::endl; err->Release(); }
        return false;
    }
    if (FAILED(D3DCompile(gPS_HLSL, strlen(gPS_HLSL), nullptr, nullptr, nullptr,
        "main", "ps_5_0", 0, 0, &psBlob, &err))) {
        if (err) { std::cout << (char*)err->GetBufferPointer() << std::endl; err->Release(); }
        if (vsBlob) vsBlob->Release();
        return false;
    }
    gDevice->CreateVertexShader(vsBlob->GetBufferPointer(), vsBlob->GetBufferSize(), nullptr, &gVS);
    gDevice->CreatePixelShader(psBlob->GetBufferPointer(), psBlob->GetBufferSize(), nullptr, &gPS);

    // Input layout describes our vertex format for the IA stage
    D3D11_INPUT_ELEMENT_DESC il[] = {
        { "POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 0,                          D3D11_INPUT_PER_VERTEX_DATA, 0 },
        { "COLOR",    0, DXGI_FORMAT_R32G32B32_FLOAT, 0, D3D11_APPEND_ALIGNED_ELEMENT, D3D11_INPUT_PER_VERTEX_DATA, 0 }
    };
    gDevice->CreateInputLayout(il, _countof(il), vsBlob->GetBufferPointer(), vsBlob->GetBufferSize(), &gInputLayout);
    vsBlob->Release(); psBlob->Release();

    // Constant buffer for rotation angle
    D3D11_BUFFER_DESC cbd{};
    cbd.Usage = D3D11_USAGE_DEFAULT;
    cbd.ByteWidth = 16; // must be multiple of 16 bytes
    cbd.BindFlags = D3D11_BIND_CONSTANT_BUFFER;

    HRESULT hr = gDevice->CreateBuffer(&cbd, nullptr, &gCB);
    if (FAILED(hr)) return false;

    // Bind it once (to slot 0)
    gCtx->VSSetConstantBuffers(0, 1, &gCB);


    return true;
}

// ===== Per-frame rendering =====
static void Render(float t)
{
    if (!gCtx || !gRTV) return;

    const float clear[4] = { 0.10f, 0.12f, 0.16f, 1.0f };
    gCtx->OMSetRenderTargets(1, &gRTV, nullptr);
    gCtx->ClearRenderTargetView(gRTV, clear);

    UINT stride = sizeof(Vtx), offset = 0;
    gCtx->IASetVertexBuffers(0, 1, &gVB, &stride, &offset);
    gCtx->IASetInputLayout(gInputLayout);
    gCtx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    gCtx->VSSetShader(gVS, nullptr, 0);
    gCtx->PSSetShader(gPS, nullptr, 0);

    // update angle constant buffer
    float angle = t; // radians
    gCtx->UpdateSubresource(gCB, 0, nullptr, &angle, 0, 0);


    gCtx->Draw(3, 0);
    gSwapChain->Present(1, 0); // vsync
}

// ===== Win32 boilerplate =====

ATOM MyRegisterClass(HINSTANCE hInstance)
{
    WNDCLASSEXW wcex{};
    wcex.cbSize = sizeof(WNDCLASSEX);
    wcex.style = CS_HREDRAW | CS_VREDRAW;
    wcex.lpfnWndProc = WndProc;
    wcex.hInstance = hInstance;
    wcex.hIcon = LoadIcon(hInstance, MAKEINTRESOURCE(IDI_GRAPHICS));
    wcex.hCursor = LoadCursor(nullptr, IDC_ARROW);
    wcex.hbrBackground = (HBRUSH)(COLOR_WINDOW + 1);
    wcex.lpszMenuName = MAKEINTRESOURCEW(IDC_GRAPHICS);
    wcex.lpszClassName = szWindowClass;
    wcex.hIconSm = LoadIcon(wcex.hInstance, MAKEINTRESOURCE(IDI_SMALL));
    return RegisterClassExW(&wcex);
}

BOOL InitInstance(HINSTANCE hInstance, int nCmdShow)
{
    hInst = hInstance;
    HWND hWnd = CreateWindowW(szWindowClass, szTitle, WS_OVERLAPPEDWINDOW,
        CW_USEDEFAULT, 0, 1280, 720, nullptr, nullptr, hInstance, nullptr);
    if (!hWnd) return FALSE;
    ShowWindow(hWnd, nCmdShow);
    UpdateWindow(hWnd);
    return TRUE;
}

LRESULT CALLBACK WndProc(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam)
{
    switch (msg)
    {
    case WM_SIZE:
        if (gSwapChain) {
            DestroyBackbufferRTV();
            UINT w = LOWORD(lParam), h = HIWORD(lParam);
            if (w > 0 && h > 0)
                gSwapChain->ResizeBuffers(0, w, h, DXGI_FORMAT_UNKNOWN, 0);
            CreateBackbufferRTV();
            // update viewport
            D3D11_VIEWPORT vp{ 0,0, float(w), float(h), 0,1 };
            if (gCtx) gCtx->RSSetViewports(1, &vp);
        }
        return 0;
    case WM_COMMAND:
        switch (LOWORD(wParam)) {
        case IDM_ABOUT: DialogBox(hInst, MAKEINTRESOURCE(IDD_ABOUTBOX), hWnd, About); break;
        case IDM_EXIT:  DestroyWindow(hWnd); break;
        default: return DefWindowProc(hWnd, msg, wParam, lParam);
        }
        break;
    case WM_DESTROY: PostQuitMessage(0); break;
    default: return DefWindowProc(hWnd, msg, wParam, lParam);
    }
    return 0;
}

INT_PTR CALLBACK About(HWND hDlg, UINT message, WPARAM wParam, LPARAM lParam)
{
    UNREFERENCED_PARAMETER(lParam);
    if (message == WM_INITDIALOG) return (INT_PTR)TRUE;
    if (message == WM_COMMAND) {
        if (LOWORD(wParam) == IDOK || LOWORD(wParam) == IDCANCEL) {
            EndDialog(hDlg, LOWORD(wParam)); return (INT_PTR)TRUE;
        }
    }
    return (INT_PTR)FALSE;
}
