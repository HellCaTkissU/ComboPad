#include "webview.h"

#include <objidl.h>
#include <shlwapi.h>

#include <atomic>
#include <memory>
#include <vector>

#include "lang.h"
#include "log.h"
#include "resource.h"

namespace {

// ---------------------------------------------------------------- загрузчик

using CreateEnvFn = HRESULT(STDAPICALLTYPE*)(PCWSTR browserFolder, PCWSTR userDataFolder, IUnknown* options,
                                              IUnknown* handler);
using GetVersionFn = HRESULT(STDAPICALLTYPE*)(PCWSTR browserFolder, LPWSTR* version);

std::wstring exeDir() {
    wchar_t path[MAX_PATH * 2] = {};
    GetModuleFileNameW(nullptr, path, MAX_PATH * 2);
    std::wstring s = path;
    const size_t slash = s.find_last_of(L'\\');
    return slash == std::wstring::npos ? L"." : s.substr(0, slash);
}

bool sameFile(const std::wstring& path, const void* data, DWORD size) {
    HANDLE f = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, 0,
                           nullptr);
    if (f == INVALID_HANDLE_VALUE) return false;
    std::vector<char> buf(size + 1);
    DWORD got = 0;
    const BOOL ok = ReadFile(f, buf.data(), size + 1, &got, nullptr);
    CloseHandle(f);
    return ok && got == size && memcmp(buf.data(), data, size) == 0;
}

// WebView2Loader.dll: рядом с ComboPad.exe или из ресурса exe в папку данных.
HMODULE loadLoader(const std::wstring& dataDir) {
    static HMODULE mod = nullptr;
    if (mod) return mod;
    const std::wstring local = exeDir() + L"\\WebView2Loader.dll";
    if (GetFileAttributesW(local.c_str()) != INVALID_FILE_ATTRIBUTES)
        mod = LoadLibraryExW(local.c_str(), nullptr, LOAD_WITH_ALTERED_SEARCH_PATH);
    if (mod) return mod;

    HRSRC res = FindResourceW(nullptr, MAKEINTRESOURCEW(IDR_WV2LOADER), MAKEINTRESOURCEW(10) /*RT_RCDATA*/);
    if (!res) return nullptr;
    HGLOBAL h = LoadResource(nullptr, res);
    const DWORD size = SizeofResource(nullptr, res);
    const void* data = h ? LockResource(h) : nullptr;
    if (!data || !size) return nullptr;
    CreateDirectoryW(dataDir.c_str(), nullptr);
    const std::wstring path = dataDir + L"\\WebView2Loader.dll";
    if (!sameFile(path, data, size)) {
        const std::wstring tmp = path + L".tmp";
        HANDLE f = CreateFileW(tmp.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (f == INVALID_HANDLE_VALUE) return nullptr;
        DWORD put = 0;
        const BOOL ok = WriteFile(f, data, size, &put, nullptr);
        CloseHandle(f);
        if (!ok || put != size || !MoveFileExW(tmp.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING)) {
            DeleteFileW(tmp.c_str());
            return nullptr;
        }
    }
    mod = LoadLibraryExW(path.c_str(), nullptr, LOAD_WITH_ALTERED_SEARCH_PATH);
    return mod;
}

// ---------------------------------------------------------------- COM без SDK

// Вызов метода COM-объекта по номеру в таблице методов (0–2 — IUnknown).
template <typename... A>
HRESULT vcall(IUnknown* obj, int index, A... args) {
    using Fn = HRESULT(STDMETHODCALLTYPE*)(IUnknown*, A...);
    return reinterpret_cast<Fn>((*reinterpret_cast<void***>(obj))[index])(obj, args...);
}

void release(IUnknown*& p) {
    if (p) p->Release();
    p = nullptr;
}

constexpr GUID kIidAgile = {0x94ea2b94, 0xe9cc, 0x49e0, {0xc0, 0xff, 0xee, 0x64, 0xca, 0x8f, 0x5b, 0x90}};
constexpr GUID kIidEnvCompleted = {0x4e8a3389, 0xc9d8, 0x4bd2, {0xb6, 0xb5, 0x12, 0x4f, 0xee, 0x6c, 0xc1, 0x4d}};
constexpr GUID kIidCtlCompleted = {0x6c4819f3, 0xc9b7, 0x4260, {0x81, 0x27, 0xc9, 0xf5, 0xbd, 0xe7, 0xf6, 0x8c}};
constexpr GUID kIidMessageHandler = {0x57213f19, 0x00e6, 0x49fa, {0x8e, 0x07, 0x89, 0x8e, 0xa0, 0x1e, 0xcb, 0xd2}};
constexpr GUID kIidNavCompleted = {0xd33a35bf, 0x1c49, 0x4f98, {0x93, 0xab, 0x00, 0x6e, 0x05, 0x33, 0xfe, 0x1c}};
constexpr GUID kIidCaptureCompleted = {0x697e05e9, 0x3d8f, 0x45fa, {0x96, 0xf4, 0x8f, 0xfe, 0x1e, 0xde, 0xda, 0xf5}};
constexpr GUID kIidController2 = {0xc979903e, 0xd4ca, 0x4228, {0x92, 0xeb, 0x47, 0xee, 0x3f, 0xa9, 0x6e, 0xab}};
constexpr GUID kIidSettings3 = {0xfdb5ab74, 0xaf33, 0x4854, {0x84, 0xf0, 0x0a, 0x63, 0x1d, 0xeb, 0x5e, 0xba}};

// Обработчик-колбэк: IUnknown + единственный метод Invoke (как все *Handler в WebView2).
template <typename... A>
class Handler final : public IUnknown {
public:
    Handler(const GUID& iid, std::function<HRESULT(A...)> fn) : iid_(iid), fn_(std::move(fn)) {}

    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** out) override {
        if (!out) return E_POINTER;
        if (IsEqualIID(riid, IID_IUnknown) || IsEqualIID(riid, iid_) || IsEqualIID(riid, kIidAgile)) {
            *out = static_cast<IUnknown*>(this);
            AddRef();
            return S_OK;
        }
        *out = nullptr;
        return E_NOINTERFACE;
    }
    ULONG STDMETHODCALLTYPE AddRef() override { return ++refs_; }
    ULONG STDMETHODCALLTYPE Release() override {
        const ULONG r = --refs_;
        if (r == 0) delete this;
        return r;
    }
    virtual HRESULT STDMETHODCALLTYPE Invoke(A... args) { return fn_ ? fn_(args...) : S_OK; }

private:
    ~Handler() = default;
    std::atomic<ULONG> refs_{1};
    GUID iid_;
    std::function<HRESULT(A...)> fn_;
};

template <typename... A>
IUnknown* makeHandler(const GUID& iid, std::function<HRESULT(A...)> fn) {
    return new Handler<A...>(iid, std::move(fn));
}

struct Color {
    BYTE a, r, g, b;
};

struct Token {  // EventRegistrationToken
    __int64 value;
};

// Номера методов (WebView2.h).
namespace env { constexpr int CreateController = 3; }
namespace ctl {
constexpr int PutIsVisible = 4, PutBounds = 6, MoveFocus = 12, NotifyParentMoved = 23, Close = 24,
              GetCoreWebView2 = 25, PutDefaultBackgroundColor = 27;
}
namespace wv {
constexpr int GetSettings = 3, NavigateToString = 6, AddNavigationCompleted = 15, CapturePreview = 30,
              PostWebMessageAsJson = 32, AddWebMessageReceived = 34;
}
namespace settings {
constexpr int PutIsStatusBarEnabled = 10, PutAreDevToolsEnabled = 12, PutAreDefaultContextMenusEnabled = 14,
              PutIsZoomControlEnabled = 18, PutAreBrowserAcceleratorKeysEnabled = 24;
}
namespace args {
constexpr int MessageTryGetString = 5, NavIsSuccess = 3;
}

std::string hrText(HRESULT hr) {
    char buf[32];
    snprintf(buf, sizeof buf, "0x%08lX", static_cast<unsigned long>(hr));
    return buf;
}

// Пока объект WebView жив — колбэки работают; после destroy() они ничего не делают.
std::shared_ptr<int> g_token;

}  // namespace

std::wstring WebView::runtimeVersion(const std::wstring& dataDir) {
    HMODULE mod = loadLoader(dataDir);
    if (!mod) return {};
    auto get = reinterpret_cast<GetVersionFn>(GetProcAddress(mod, "GetAvailableCoreWebView2BrowserVersionString"));
    if (!get) return {};
    LPWSTR ver = nullptr;
    std::wstring out;
    if (SUCCEEDED(get(nullptr, &ver)) && ver) out = ver;
    if (ver) CoTaskMemFree(ver);
    return out;
}

bool WebView::create(HWND parent, const std::wstring& dataDir, const std::wstring& html, bool dark,
                     MessageFn onMessage, ReadyFn onReady) {
    destroy();
    parent_ = parent;
    html_ = html;
    dark_ = dark;
    onMessage_ = std::move(onMessage);
    onReady_ = std::move(onReady);
    auto fail = [this](const std::string& why) {
        if (onReady_) onReady_(false, why);
        return false;
    };

    HMODULE mod = loadLoader(dataDir);
    if (!mod) return fail(tr("не удалось загрузить WebView2Loader.dll", "could not load WebView2Loader.dll"));
    auto createEnv =
        reinterpret_cast<CreateEnvFn>(GetProcAddress(mod, "CreateCoreWebView2EnvironmentWithOptions"));
    if (!createEnv) return fail(tr("в WebView2Loader.dll нет нужной функции", "WebView2Loader.dll lacks a required function"));

    g_token = std::make_shared<int>(0);
    std::weak_ptr<int> alive = g_token;
    const std::wstring userData = dataDir + L"\\WebView2";

    IUnknown* envHandler = makeHandler<HRESULT, IUnknown*>(
        kIidEnvCompleted, [this, alive](HRESULT hr, IUnknown* environment) -> HRESULT {
            if (alive.expired()) return S_OK;
            if (FAILED(hr) || !environment) {
                if (onReady_) onReady_(false, tr("движок WebView2 не запустился (", "the WebView2 engine did not start (") + hrText(hr) + ")");
                return S_OK;
            }
            env_ = environment;
            env_->AddRef();
            IUnknown* ctlHandler = makeHandler<HRESULT, IUnknown*>(
                kIidCtlCompleted, [this, alive](HRESULT hr2, IUnknown* controller) -> HRESULT {
                    if (alive.expired()) return S_OK;
                    if (FAILED(hr2) || !controller) {
                        if (onReady_) onReady_(false, tr("окно WebView2 не создалось (", "the WebView2 window was not created (") + hrText(hr2) + ")");
                        return S_OK;
                    }
                    controller_ = controller;
                    controller_->AddRef();
                    vcall(controller_, ctl::GetCoreWebView2, &view_);
                    if (!view_) {
                        if (onReady_) onReady_(false, tr("WebView2 не отдал страницу", "WebView2 did not provide the page"));
                        return S_OK;
                    }
                    setDark(dark_);

                    IUnknown* st = nullptr;
                    if (SUCCEEDED(vcall(view_, wv::GetSettings, &st)) && st) {
                        vcall(st, settings::PutIsStatusBarEnabled, FALSE);
                        vcall(st, settings::PutAreDevToolsEnabled, FALSE);
                        vcall(st, settings::PutAreDefaultContextMenusEnabled, FALSE);
                        vcall(st, settings::PutIsZoomControlEnabled, FALSE);
                        IUnknown* st3 = nullptr;
                        if (SUCCEEDED(st->QueryInterface(kIidSettings3, reinterpret_cast<void**>(&st3))) && st3) {
                            vcall(st3, settings::PutAreBrowserAcceleratorKeysEnabled, FALSE);
                            st3->Release();
                        }
                        st->Release();
                    }

                    Token tok{};
                    IUnknown* msg = makeHandler<IUnknown*, IUnknown*>(
                        kIidMessageHandler, [this, alive](IUnknown*, IUnknown* a) -> HRESULT {
                            if (alive.expired() || !a) return S_OK;
                            LPWSTR text = nullptr;
                            if (SUCCEEDED(vcall(a, args::MessageTryGetString, &text)) && text) {
                                const std::string utf8 = logx::toUtf8(text);
                                CoTaskMemFree(text);
                                if (onMessage_) onMessage_(utf8);
                            }
                            return S_OK;
                        });
                    vcall(view_, wv::AddWebMessageReceived, msg, &tok);
                    msg->Release();

                    IUnknown* nav = makeHandler<IUnknown*, IUnknown*>(
                        kIidNavCompleted, [this, alive](IUnknown*, IUnknown* a) -> HRESULT {
                            if (alive.expired() || ready_) return S_OK;
                            BOOL ok = TRUE;
                            if (a) vcall(a, args::NavIsSuccess, &ok);
                            ready_ = ok != FALSE;
                            if (onReady_) onReady_(ready_, ready_ ? "" : tr("страница не загрузилась", "the page did not load"));
                            return S_OK;
                        });
                    vcall(view_, wv::AddNavigationCompleted, nav, &tok);
                    nav->Release();

                    resize();
                    vcall(controller_, ctl::PutIsVisible, TRUE);
                    const HRESULT nh = vcall(view_, wv::NavigateToString, html_.c_str());
                    if (FAILED(nh) && onReady_) onReady_(false, tr("страница не открылась (", "the page did not open (") + hrText(nh) + ")");
                    return S_OK;
                });
            const HRESULT ch = vcall(env_, env::CreateController, parent_, ctlHandler);
            ctlHandler->Release();
            if (FAILED(ch) && onReady_) onReady_(false, tr("окно WebView2 не создалось (", "the WebView2 window was not created (") + hrText(ch) + ")");
            return S_OK;
        });
    const HRESULT hr = createEnv(nullptr, userData.c_str(), nullptr, envHandler);
    envHandler->Release();
    if (FAILED(hr)) {
        g_token.reset();
        return fail(hr == HRESULT_FROM_WIN32(ERROR_FILE_NOT_FOUND)
                        ? std::string(tr("WebView2 Runtime не установлен", "WebView2 Runtime is not installed"))
                        : tr("движок WebView2 не запустился (", "the WebView2 engine did not start (") + hrText(hr) + ")");
    }
    return true;
}

void WebView::destroy() {
    g_token.reset();
    ready_ = false;
    if (controller_) vcall(controller_, ctl::Close);
    release(view_);
    release(controller_);
    release(env_);
}

void WebView::resize() {
    if (!controller_ || !parent_) return;
    RECT rc{};
    GetClientRect(parent_, &rc);
    vcall(controller_, ctl::PutBounds, rc);
}

void WebView::parentMoved() {
    if (controller_) vcall(controller_, ctl::NotifyParentMoved);
}

void WebView::focus() {
    if (controller_) vcall(controller_, ctl::MoveFocus, 0 /*PROGRAMMATIC*/);
}

void WebView::setVisible(bool visible) {
    if (controller_) vcall(controller_, ctl::PutIsVisible, visible ? TRUE : FALSE);
}

void WebView::setDark(bool dark) {
    dark_ = dark;
    if (!controller_) return;
    IUnknown* c2 = nullptr;
    if (SUCCEEDED(controller_->QueryInterface(kIidController2, reinterpret_cast<void**>(&c2))) && c2) {
        const Color c = dark ? Color{255, 0x0A, 0x0F, 0x1E} : Color{255, 0xF3, 0xF5, 0xFA};
        vcall(c2, ctl::PutDefaultBackgroundColor, c);
        c2->Release();
    }
}

void WebView::post(const std::string& utf8Json) {
    if (!view_) return;
    const std::wstring w = logx::fromUtf8(utf8Json);
    vcall(view_, wv::PostWebMessageAsJson, w.c_str());
}

void WebView::capture(const std::wstring& pngPath, std::function<void(bool)> done) {
    if (!view_) {
        if (done) done(false);
        return;
    }
    IStream* stream = nullptr;
    if (FAILED(SHCreateStreamOnFileEx(pngPath.c_str(), STGM_CREATE | STGM_WRITE, FILE_ATTRIBUTE_NORMAL, TRUE, nullptr,
                                      &stream)) ||
        !stream) {
        if (done) done(false);
        return;
    }
    IUnknown* h = makeHandler<HRESULT>(kIidCaptureCompleted, [stream, done](HRESULT hr) -> HRESULT {
        stream->Commit(STGC_DEFAULT);
        stream->Release();
        if (done) done(SUCCEEDED(hr));
        return S_OK;
    });
    const HRESULT hr = vcall(view_, wv::CapturePreview, 0 /*PNG*/, static_cast<IUnknown*>(stream), h);
    h->Release();
    if (FAILED(hr)) {
        // обработчик не будет вызван
        stream->Release();
        if (done) done(false);
    }
}
