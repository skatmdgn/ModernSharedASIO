#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include "modern_asio/output_endpoint.hpp"
#include "modern_asio/output_policy.hpp"
#include "modern_asio/wasapi_shared_renderer.hpp"
#include <audioclient.h>
#include <initguid.h>
#include <functiondiscoverykeys_devpkey.h>
#include <propsys.h>
#include <wrl/client.h>
#include <algorithm>
#include <string>
#include <vector>

using Microsoft::WRL::ComPtr;
namespace modern_asio {
namespace {
constexpr wchar_t kSettings[] = L"Software\\ModernSharedASIO";
constexpr wchar_t kDeviceValue[] = L"OutputDeviceId";
struct Choice {
    std::wstring id, label;
    bool operator==(const Choice&) const = default;
};
struct Panel {
    IMMDeviceEnumerator* enumerator;
    const WasapiSharedRenderer& renderer;
    std::wstring pending;
    std::vector<Choice> choices;
    long active, requested;
    const std::atomic<long>& reported;
    const std::atomic<std::uint64_t>& host;
    const std::atomic<std::uint64_t>& fifo;
    bool refreshing{false};
};
constexpr int kList = 101;
constexpr int kSize = 103;
constexpr UINT_PTR kRefresh = 102;

bool active_with_rate(IMMDevice* device, std::uint32_t rate) {
    if (!device) return false;
    DWORD state = 0;
    if (FAILED(device->GetState(&state)) || state != DEVICE_STATE_ACTIVE) return false;
    ComPtr<IAudioClient> audio;
    if (FAILED(device->Activate(__uuidof(IAudioClient), CLSCTX_INPROC_SERVER,
                                nullptr, reinterpret_cast<void**>(audio.GetAddressOf()))))
        return false;
    WAVEFORMATEX* mix = nullptr;
    const HRESULT hr = audio->GetMixFormat(&mix);
    const bool match = SUCCEEDED(hr) && mix && output_path(rate, mix->nSamplesPerSec, mix->nChannels)
                       != OutputPath::unavailable;
    CoTaskMemFree(mix);
    return match;
}

// Only the modal UI thread enumerates these devices. No audio client activation.
bool refresh_panel(HWND dialog, Panel& panel) {
    if (panel.refreshing) return false;
    panel.refreshing=true;
    struct Reset { bool& flag; ~Reset(){flag=false;} } reset{panel.refreshing};
    const auto now=GetTickCount64();
    auto status=[now](std::uint64_t stamp){
        return stamp && (now<=stamp || now-stamp<1100)?L"signal":L"-";
    };
    wchar_t line[140]{};
    swprintf_s(line,L"Host: %ls     FIFO: %ls     Render: %ls",
        status(panel.host.load()),status(panel.fifo.load()),status(panel.renderer.signal_tick()));
    SetDlgItemTextW(dialog,104,line);
    const auto rate=panel.renderer.device_info().sample_rate;
    const auto delay=panel.renderer.delay_reading();
    const auto stats=panel.renderer.stats();
    if(rate && delay.reliable(rate))
        swprintf_s(line,L"Clock %.2f ms   ASIO %.2f ms   Underruns %llu",
            1000.0*delay.median/rate,1000.0*panel.reported.load()/rate,
            static_cast<unsigned long long>(stats.underrun_events));
    else swprintf_s(line,L"Clock pending   ASIO %ld frames   Underruns %llu",
            panel.reported.load(),static_cast<unsigned long long>(stats.underrun_events));
    SetDlgItemTextW(dialog,105,line);
    ComPtr<IMMDeviceCollection> devices;
    if (FAILED(panel.enumerator->EnumAudioEndpoints(eRender,DEVICE_STATE_ACTIVE,
                                                    devices.GetAddressOf()))) return false;
    UINT count=0;
    if (FAILED(devices->GetCount(&count))) return false;
    const auto opened=panel.renderer.stream_running() ?
        panel.renderer.opened_output_id() : std::wstring{};
    std::vector<Choice> next{{{},L"Follow Windows default output (automatic)"}};
    for (UINT i=0;i<count;++i) {
        ComPtr<IMMDevice> device;
        if (FAILED(devices->Item(i,device.GetAddressOf()))) continue;
        DWORD state=0;
        if (FAILED(device->GetState(&state)) || state!=DEVICE_STATE_ACTIVE) continue;
        LPWSTR raw=nullptr;
        if (FAILED(device->GetId(&raw))) continue;
        std::wstring id(raw);
        CoTaskMemFree(raw);
        std::wstring name=L"Audio endpoint";
        ComPtr<IPropertyStore> props;
        if (SUCCEEDED(device->OpenPropertyStore(STGM_READ,props.GetAddressOf()))) {
            PROPVARIANT value{};
            if (SUCCEEDED(props->GetValue(PKEY_Device_FriendlyName,&value)) &&
                value.vt==VT_LPWSTR && value.pwszVal) name=value.pwszVal;
            PropVariantClear(&value);
        }
        if (id==opened) name=L"[Playing] "+name;
        next.push_back({id,name});
    }
    if (next==panel.choices) return true;
    HWND list=GetDlgItem(dialog,kList);
    const auto top=SendMessageW(list,LB_GETTOPINDEX,0,0);
    SendMessageW(list,WM_SETREDRAW,FALSE,0);
    SendMessageW(list,LB_RESETCONTENT,0,0);
    int selected=-1;
    for (const auto& item : next) {
        auto index=SendMessageW(list,LB_ADDSTRING,0,reinterpret_cast<LPARAM>(item.label.c_str()));
        if (index<0) {
            SendMessageW(list,LB_RESETCONTENT,0,0);
            next.clear();
            selected=-1;
            break;
        }
        if (item.id==panel.pending) selected=static_cast<int>(index);
    }
    panel.choices.swap(next);
    // Do not silently overwrite a temporarily disconnected preference with default.
    if (top>0) SendMessageW(list,LB_SETTOPINDEX,top,0);
    SendMessageW(list,LB_SETCURSEL,selected,0);
    EnableWindow(GetDlgItem(dialog,IDOK),selected>=0);
    SendMessageW(list,WM_SETREDRAW,TRUE,0);
    InvalidateRect(list,nullptr,TRUE);
    return selected>=0;
}

INT_PTR CALLBACK panel_proc(HWND dialog, UINT message, WPARAM wparam, LPARAM lparam) {
    if (message == WM_INITDIALOG) {
        auto* panel = reinterpret_cast<Panel*>(lparam);
        SetWindowLongPtrW(dialog, DWLP_USER, reinterpret_cast<LONG_PTR>(panel));
        SetWindowTextW(dialog, L"Modern Shared Audio - Output device");
        RECT rect{};
        GetClientRect(dialog, &rect);
        const int width = rect.right - rect.left;
        const int height = rect.bottom - rect.top;
        HINSTANCE instance = reinterpret_cast<HINSTANCE>(GetWindowLongPtrW(dialog, GWLP_HINSTANCE));
        HWND list = CreateWindowExW(WS_EX_CLIENTEDGE, L"LISTBOX", L"",
            WS_CHILD | WS_VISIBLE | WS_VSCROLL | WS_TABSTOP | LBS_NOTIFY | LBS_NOINTEGRALHEIGHT,
            12, 12, width - 24, height - 151, dialog,
            reinterpret_cast<HMENU>(static_cast<INT_PTR>(kList)), instance, nullptr);
        HWND apply = CreateWindowExW(0, L"BUTTON", L"Apply",
            WS_CHILD | WS_VISIBLE | BS_DEFPUSHBUTTON, width - 184, height - 36,
            80, 25, dialog, reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDOK)),
            instance, nullptr);
        HWND cancel = CreateWindowExW(0, L"BUTTON", L"Cancel",
            WS_CHILD | WS_VISIBLE, width - 94, height - 36,
            80, 25, dialog, reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDCANCEL)),
            instance, nullptr);
        HWND latency=CreateWindowExW(0,L"STATIC",L"",WS_CHILD|WS_VISIBLE,
            12,height-132,width-24,23,dialog,reinterpret_cast<HMENU>(static_cast<INT_PTR>(105)),instance,nullptr);
        HWND meter=CreateWindowExW(0,L"STATIC",L"",WS_CHILD|WS_VISIBLE,
            12,height-105,width-24,23,dialog,reinterpret_cast<HMENU>(static_cast<INT_PTR>(104)),instance,nullptr);
        const auto title=L"ASIO frames (active: "+std::to_wstring(panel->active)+L")";
        HWND label=CreateWindowExW(0,L"STATIC",title.c_str(),WS_CHILD|WS_VISIBLE,
            12,height-73,width-140,24,dialog,nullptr,instance,nullptr);
        HWND combo=CreateWindowExW(0,L"COMBOBOX",L"",
            WS_CHILD|WS_VISIBLE|WS_TABSTOP|CBS_DROPDOWNLIST,width-120,height-78,108,165,
            dialog,reinterpret_cast<HMENU>(static_cast<INT_PTR>(kSize)),instance,nullptr);
        if (!latency || !meter || !combo || !label || !list || !apply || !cancel) { EndDialog(dialog,-1); return TRUE; }
        HFONT font = reinterpret_cast<HFONT>(GetStockObject(DEFAULT_GUI_FONT));
        for (HWND child : {list, apply, cancel, label, combo, meter, latency})
            SendMessageW(child, WM_SETFONT, reinterpret_cast<WPARAM>(font), TRUE);
        for(long n : {128L,256L,512L,1024L}) {
            auto text=std::to_wstring(n);
            auto i=SendMessageW(combo,CB_ADDSTRING,0,reinterpret_cast<LPARAM>(text.c_str()));
            if(i<0){EndDialog(dialog,-1);return TRUE;}
            SendMessageW(combo,CB_SETITEMDATA,i,n);
            if(n==panel->requested)SendMessageW(combo,CB_SETCURSEL,i,0);
        }
        EnableWindow(apply,FALSE);
        refresh_panel(dialog,*panel);
        if (!SetTimer(dialog,kRefresh,500,nullptr)) EndDialog(dialog,-1);
        return TRUE;
    }
    auto* panel=reinterpret_cast<Panel*>(GetWindowLongPtrW(dialog,DWLP_USER));
    if (message==WM_DESTROY) {
        KillTimer(dialog,kRefresh);
        return TRUE;
    }
    if (!panel) return FALSE;
    if (message==WM_TIMER && wparam==kRefresh) {
        refresh_panel(dialog,*panel);
        return TRUE;
    }
    if (message == WM_COMMAND) {
        const int command = LOWORD(wparam);
        if (command==kList && HIWORD(wparam)==LBN_SELCHANGE) {
            const auto selected=SendDlgItemMessageW(dialog,kList,LB_GETCURSEL,0,0);
            if (selected>=0 && static_cast<std::size_t>(selected)<panel->choices.size()) {
                panel->pending=panel->choices[selected].id;
                EnableWindow(GetDlgItem(dialog,IDOK),TRUE);
            }
            return TRUE;
        }
        if (command==IDOK || (command==kList && HIWORD(wparam)==LBN_DBLCLK)) {
            const auto idx=SendDlgItemMessageW(dialog,kSize,CB_GETCURSEL,0,0);
            if(idx==CB_ERR)return TRUE;
            const auto size=SendDlgItemMessageW(dialog,kSize,CB_GETITEMDATA,idx,0);
            if(size!=128 && size!=256 && size!=512 && size!=1024)return TRUE;
            panel->requested=static_cast<long>(size);
            if (!refresh_panel(dialog,*panel)) return TRUE;
            const auto selected=SendDlgItemMessageW(dialog,kList,LB_GETCURSEL,0,0);
            if (selected>=0 && static_cast<std::size_t>(selected)<panel->choices.size() &&
                panel->choices[selected].id==panel->pending)
                EndDialog(dialog,selected+1);
            return TRUE;
        }
        if (command == IDCANCEL) { EndDialog(dialog, 0); return TRUE; }
    }
    if (message == WM_CLOSE) { EndDialog(dialog, 0); return TRUE; }
    return FALSE;
}
} // namespace

std::wstring configured_output_device_id() {
    HKEY key = nullptr;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, kSettings, 0, KEY_QUERY_VALUE, &key) != ERROR_SUCCESS)
        return {};
    wchar_t value[1024]{};
    DWORD bytes = sizeof(value), type = 0;
    const auto result = RegQueryValueExW(key, kDeviceValue, nullptr, &type,
                                        reinterpret_cast<BYTE*>(value), &bytes);
    RegCloseKey(key);
    if (result != ERROR_SUCCESS || type != REG_SZ || bytes < sizeof(wchar_t) ||
        bytes > sizeof(value)) return {};
    value[1023] = L'\0';
    return value;
}

HRESULT resolve_output_endpoint(IMMDeviceEnumerator* enumerator, IMMDevice** output,
                                std::wstring& opened_id,
                                std::uint32_t required_rate, bool default_only) {
    if (!enumerator || !output) return E_POINTER;
    *output = nullptr;
    opened_id.clear();
    ComPtr<IMMDevice> device;
    const auto preferred = configured_output_device_id();
    if (!default_only && !preferred.empty()) {
        if (SUCCEEDED(enumerator->GetDevice(preferred.c_str(), device.GetAddressOf())) &&
            !active_with_rate(device.Get(), required_rate))
            device.Reset();
    }
    if (!device) {
        HRESULT hr = enumerator->GetDefaultAudioEndpoint(eRender, eConsole,
                                                         device.GetAddressOf());
        if (FAILED(hr)) return hr;
        if (!active_with_rate(device.Get(), required_rate))
            return AUDCLNT_E_UNSUPPORTED_FORMAT;
    }
    LPWSTR raw_id = nullptr;
    const HRESULT hr = device->GetId(&raw_id);
    if (FAILED(hr)) return hr;
    opened_id = raw_id;
    CoTaskMemFree(raw_id);
    *output = device.Detach();
    return S_OK;
}

bool route_still_active(IMMDeviceEnumerator* enumerator, const std::wstring& opened) {
    if(!enumerator || opened.empty())return false;
    const auto preference=configured_output_device_id();
    ComPtr<IMMDevice> device;
    if(!preference.empty()){
        if(preference!=opened || FAILED(enumerator->GetDevice(preference.c_str(),
            device.GetAddressOf())))return false;
    }else{
        if(FAILED(enumerator->GetDefaultAudioEndpoint(eRender,eConsole,
            device.GetAddressOf())))return false;
        LPWSTR id=nullptr;
        if(FAILED(device->GetId(&id)))return false;
        const bool same=opened==id;
        CoTaskMemFree(id);
        if(!same)return false;
    }
    DWORD state=0;
    return SUCCEEDED(device->GetState(&state)) && state==DEVICE_STATE_ACTIVE;
}

bool show_output_device_panel(HWND parent, const WasapiSharedRenderer& renderer, long active, long& choice, const std::atomic<long>& reported,
                              const std::atomic<std::uint64_t>& host_tick,
                              const std::atomic<std::uint64_t>& fifo_tick) {
    // The Cubase UI thread can already be in either COM apartment.
    const HRESULT init = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    if (FAILED(init) && init != RPC_E_CHANGED_MODE) return false;
    struct Uninit { HRESULT hr; ~Uninit() { if (SUCCEEDED(hr)) CoUninitialize(); } } guard{init};
    ComPtr<IMMDeviceEnumerator> enumerator;
    if (FAILED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr,
                                CLSCTX_INPROC_SERVER, IID_PPV_ARGS(enumerator.GetAddressOf()))))
        return false;
    Panel panel{enumerator.Get(),renderer,configured_output_device_id(),{},active,choice,reported,host_tick,fifo_tick};
    choice=0;
    // No .rc resource or activation context is needed for this dialog.
    struct alignas(DWORD) Template {
        DLGTEMPLATE dialog{WS_CAPTION | WS_POPUP | WS_SYSMENU | DS_MODALFRAME, 0, 0, 0, 0, 320, 222};
        WORD menu{0};
        WORD window_class{0};
        WORD title{0};
    } layout;
    const INT_PTR result = DialogBoxIndirectParamW(
        GetModuleHandleW(nullptr), &layout.dialog, parent, panel_proc,
        reinterpret_cast<LPARAM>(&panel));
    if (result <= 0 || static_cast<std::size_t>(result) > panel.choices.size())
        return result == 0; // Cancel is still a successfully displayed panel.
    choice=panel.requested;
    const auto& chosen = panel.choices[static_cast<std::size_t>(result - 1)].id;
    HKEY key = nullptr;
    const auto status = RegCreateKeyExW(HKEY_CURRENT_USER, kSettings, 0, nullptr,
                                       0, KEY_SET_VALUE, nullptr, &key, nullptr);
    if (status != ERROR_SUCCESS) return false;
    const auto bytes = static_cast<DWORD>((chosen.size() + 1) * sizeof(wchar_t));
    const auto written = RegSetValueExW(key, kDeviceValue, 0, REG_SZ,
                      reinterpret_cast<const BYTE*>(chosen.c_str()), bytes);
    RegCloseKey(key);
    return written==ERROR_SUCCESS;
}
} // namespace modern_asio
#endif
