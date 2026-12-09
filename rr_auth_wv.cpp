/* rr_auth_wv.cpp - WebView2 host for the auth HTML page. */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <cstdio>
#include <cstring>
#include <string>

#include "app_resources.h"

#include <objbase.h>
#include <rpc.h>
#include <rpcndr.h>
#include <combaseapi.h>
#include "WebView2.h"
#include "wv2_cb_impl.h"

extern "C" {
    int rr_auth_activate(const char* key, char* result_json, int result_max);
    void rr_auth_get_saved_key(char* out, int max);
    int rr_run_setup(char* result_msg, int max);
}

static const int AUTH_W = 820;
static const int AUTH_H = 520;

static HWND g_auth_hwnd = NULL;
static ICoreWebView2* g_auth_wv = nullptr;
static ICoreWebView2Controller* g_auth_ctl = nullptr;
static ICoreWebView2Environment* g_auth_env = nullptr;
static int g_auth_result = 0;
static bool g_auth_page_ready = false;

static void auth_send(const std::string& msg) {
    if (!g_auth_wv) return;
    std::wstring w(msg.begin(), msg.end());
    g_auth_wv->PostWebMessageAsString(w.c_str());
}

static HRESULT navigate_auth(ICoreWebView2* webview) {
    HMODULE module = GetModuleHandleW(NULL);
    HRSRC resource = FindResourceW(module, MAKEINTRESOURCEW(IDR_AUTH_HTML), MAKEINTRESOURCEW(10));
    if (!resource) return E_FAIL;
    HGLOBAL data = LoadResource(module, resource);
    const char* bytes = static_cast<const char*>(LockResource(data));
    int size = (int)SizeofResource(module, resource);
    if (!bytes || size <= 0) return E_FAIL;
    int count = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, bytes, size, NULL, 0);
    if (!count) return E_FAIL;
    std::wstring html((size_t)count, L'\0');
    if (!MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, bytes, size, &html[0], count))
        return E_FAIL;
    return webview->NavigateToString(html.c_str());
}

static HRESULT auth_msg_cb(ICoreWebView2* sender,
    ICoreWebView2WebMessageReceivedEventArgs* args, void*) {
    (void)sender;
    if (!args) return S_OK;
    LPWSTR w = nullptr;
    if (FAILED(args->TryGetWebMessageAsString(&w)) || !w) return S_OK;
    std::string msg;
    for (const wchar_t* p = w; *p; ++p)
        if (*p < 128) msg += (char)*p;
    CoTaskMemFree(w);

    size_t c1 = msg.find(':');
    if (c1 == std::string::npos) return S_OK;
    std::string cmd = msg.substr(0, c1);
    std::string body = msg.substr(c1 + 1);

    if (cmd == "activate") {
        auth_send("status:Connecting...");
        char result[1024] = {0};
        int ok = rr_auth_activate(body.c_str(), result, sizeof(result));
        if (ok) {
            auth_send("validated:" + std::string(result));
        } else {
            auth_send("error:" + std::string(result[0] ? result : "Invalid or expired key"));
        }
    }
    else if (cmd == "launch") {
        g_auth_result = 1;
        DestroyWindow(g_auth_hwnd);
    }
    else if (cmd == "ready") {
        g_auth_page_ready = true;
        char saved[128] = {0};
        rr_auth_get_saved_key(saved, sizeof(saved));
        if (saved[0]) {
            auth_send("saved_key:" + std::string(saved));
        }
    }
    return S_OK;
}

static HRESULT auth_controller_ready(HRESULT hr, ICoreWebView2Controller* controller) {
    if (FAILED(hr) || !controller) return S_OK;
    g_auth_ctl = controller;
    g_auth_ctl->AddRef();
    RECT bounds;
    GetClientRect(g_auth_hwnd, &bounds);
    g_auth_ctl->put_Bounds(bounds);
    g_auth_ctl->put_IsVisible(TRUE);

    hr = g_auth_ctl->get_CoreWebView2(&g_auth_wv);
    if (SUCCEEDED(hr) && g_auth_wv) {
        ICoreWebView2Settings* settings = nullptr;
        if (SUCCEEDED(g_auth_wv->get_Settings(&settings)) && settings) {
            settings->put_AreDevToolsEnabled(FALSE);
            settings->put_IsStatusBarEnabled(FALSE);
            settings->put_AreDefaultContextMenusEnabled(FALSE);
            settings->Release();
        }
        COREWEBVIEW2_COLOR bg = {255, 8, 10, 16};
        ICoreWebView2Controller2* ctl2 = nullptr;
        if (SUCCEEDED(g_auth_ctl->QueryInterface(__uuidof(ICoreWebView2Controller2), (void**)&ctl2)) && ctl2) {
            ctl2->put_DefaultBackgroundColor(bg);
            ctl2->Release();
        }
        auto handler = MakeMsgCb([](ICoreWebView2* s, ICoreWebView2WebMessageReceivedEventArgs* a) {
            return auth_msg_cb(s, a, nullptr);
        });
        EventRegistrationToken token{};
        g_auth_wv->add_WebMessageReceived(handler, &token);
        handler->Release();
        navigate_auth(g_auth_wv);
    }
    return S_OK;
}

static LRESULT WINAPI auth_wnd_proc(HWND h, UINT m, WPARAM w, LPARAM l) {
    switch (m) {
    case WM_DESTROY:
        PostQuitMessage(0);
        return 0;
    case WM_SIZE:
        if (g_auth_ctl) {
            RECT bounds;
            GetClientRect(h, &bounds);
            g_auth_ctl->put_Bounds(bounds);
        }
        return 0;
    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC dc = BeginPaint(h, &ps);
        if (!g_auth_page_ready) {
            RECT rect;
            GetClientRect(h, &rect);
            FillRect(dc, &rect, static_cast<HBRUSH>(GetStockObject(BLACK_BRUSH)));
            SetTextColor(dc, RGB(107, 115, 131));
            SetBkMode(dc, TRANSPARENT);
            DrawTextW(dc, L"Loading Exile RR...", -1, &rect, DT_SINGLELINE | DT_CENTER | DT_VCENTER);
        }
        EndPaint(h, &ps);
        return 0;
    }
    }
    return DefWindowProcW(h, m, w, l);
}

extern "C" int rr_auth_webview(void) {
    HRESULT com = CoInitializeEx(NULL, COINIT_APARTMENTTHREADED);
    if (FAILED(com)) return 0;

    WNDCLASSEXW wc = {0};
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = auth_wnd_proc;
    wc.hInstance = GetModuleHandleW(NULL);
    wc.lpszClassName = L"ExileAuthWV2";
    wc.hCursor = LoadCursorW(NULL, (LPCWSTR)IDC_ARROW);
    RegisterClassExW(&wc);

    int sw = GetSystemMetrics(SM_CXSCREEN);
    int sh = GetSystemMetrics(SM_CYSCREEN);

    g_auth_hwnd = CreateWindowExW(
        WS_EX_TOPMOST,
        wc.lpszClassName, L"Exile RR",
        WS_POPUP | WS_VISIBLE,
        (sw - AUTH_W) / 2, (sh - AUTH_H) / 2, AUTH_W, AUTH_H,
        NULL, NULL, wc.hInstance, NULL);

    if (!g_auth_hwnd) {
        CoUninitialize();
        return 0;
    }

    ShowWindow(g_auth_hwnd, SW_SHOW);
    UpdateWindow(g_auth_hwnd);

    wchar_t data_dir[MAX_PATH];
    GetTempPathW(MAX_PATH, data_dir);
    wcscat_s(data_dir, L"ExileRR_AuthWV2");

    auto handler = MakeEnvCb([](HRESULT hr, ICoreWebView2Environment* env) -> HRESULT {
        if (FAILED(hr) || !env) return S_OK;
        g_auth_env = env;
        g_auth_env->AddRef();
        auto controller = MakeCtlCb(auth_controller_ready);
        env->CreateCoreWebView2Controller(g_auth_hwnd, controller);
        controller->Release();
        return S_OK;
    });
    CreateCoreWebView2EnvironmentWithOptions(nullptr, data_dir, nullptr, handler);
    handler->Release();

    MSG msg;
    while (GetMessageW(&msg, NULL, 0, 0)) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }

    if (g_auth_wv) { g_auth_wv->Release(); g_auth_wv = nullptr; }
    if (g_auth_ctl) { g_auth_ctl->Release(); g_auth_ctl = nullptr; }
    if (g_auth_env) { g_auth_env->Release(); g_auth_env = nullptr; }

    DestroyWindow(g_auth_hwnd);
    UnregisterClassW(wc.lpszClassName, wc.hInstance);
    CoUninitialize();

    return g_auth_result;
}
