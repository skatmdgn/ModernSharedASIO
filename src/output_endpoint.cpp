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
    unsigned rate;
    bool refreshing{false};
};
constexpr int kList = 101;
constexpr int kSize = 110;
constexpr long blocks[]={128,256,512,1024};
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
    ComPtr<IMMDeviceCollection> devices;
    if (FAILED(panel.enumerator->EnumAudioEndpoints(eRender,DEVICE_STATE_ACTIVE,
                                                    devices.GetAddressOf()))) return false;
    UINT count=0;
    if (FAILED(devices->GetCount(&count))) return false;
    const auto opened=panel.renderer.stream_running() ?
        panel.renderer.opened_output_id() : std::wstring{};
    std::vector<Choice> next{{{},L"Windows 기본 출력 자동 선택"}};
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
        if (id==opened) name=L"[사용 중] "+name;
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
        SetWindowTextW(dialog,L"Modern Shared Audio");
        const auto instance=reinterpret_cast<HINSTANCE>(GetWindowLongPtrW(dialog,GWLP_HINSTANCE));
        const auto font=reinterpret_cast<WPARAM>(GetStockObject(DEFAULT_GUI_FONT));
        bool valid=true;
        // All coordinates use dialog units, including the button and table rows.
        auto add=[&](const wchar_t* cls,const wchar_t* text,DWORD style,
                     int x,int y,int w,int h,int id=0,DWORD ex=0){
            RECT r{x,y,x+w,y+h};
            MapDialogRect(dialog,&r);
            auto child=CreateWindowExW(ex,cls,text,WS_CHILD|WS_VISIBLE|style,
                r.left,r.top,r.right-r.left,r.bottom-r.top,dialog,
                reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)),instance,nullptr);
            if(!child)valid=false;
            else SendMessageW(child,WM_SETFONT,font,TRUE);
            return child;
        };
        auto label=[&](const wchar_t* text,int x,int y,int w){
            add(L"STATIC",text,SS_LEFTNOWORDWRAP|SS_NOPREFIX,x,y,w,12);
        };
        label(L"출력 장치",10,8,320);
        add(L"LISTBOX",L"",WS_VSCROLL|WS_TABSTOP|LBS_NOTIFY|LBS_NOINTEGRALHEIGHT,
            10,21,322,59,kList,WS_EX_CLIENTEDGE);
        wchar_t line[120]{};
        const auto rate=panel->rate ? panel->rate : 48000u;
        swprintf_s(line,L"ASIO 버퍼    현재 %ld 프레임    /    %u Hz%ls",
                   panel->active,rate,panel->rate ? L"" : L" 예시");
        label(line,10,88,322);
        label(L"프레임",10,104,48);
        label(L"블록 시간",63,104,49);
        label(L"CPU 여유",117,104,48);
        label(L"안정성 경향",170,104,58);
        label(L"추천 작업",235,104,96);
        constexpr const wchar_t* cpu[]={L"적음",L"보통",L"넉넉함",L"가장 큼"};
        constexpr const wchar_t* stability[]={L"부하에 민감",L"중간",L"안정적",L"가장 안정적"};
        constexpr const wchar_t* use[]={L"저지연 MIDI 연주",L"가상악기 · 작곡",L"일반 작업 · 기본값",L"대형 믹스 · 마스터링"};
        for(int i=0;i<4;++i){
            const int y=119+15*i;
            const bool chosen=blocks[i]==panel->requested;
            add(L"BUTTON",std::to_wstring(blocks[i]).c_str(),
                BS_AUTORADIOBUTTON|(i==0?WS_GROUP:0)|(chosen?WS_TABSTOP:0),
                10,y-2,48,13,kSize+i);
            if(chosen)CheckDlgButton(dialog,kSize+i,BST_CHECKED);
            swprintf_s(line,L"%.2f ms",1000.0*blocks[i]/rate);
            label(line,63,y,49);
            label(cpu[i],117,y,48);
            label(stability[i],170,y,58);
            label(use[i],235,y,96);
        }
        add(L"STATIC",L"",SS_ETCHEDHORZ,10,179,322,1);
        label(L"작을수록 연주 반응이 빠르고, 클수록 CPU 처리 여유가 늘어납니다.",10,185,322);
        label(L"블록 시간은 한 블록의 처리 기한이며 전체 출력 지연과 다릅니다.",10,198,322);
        label(L"무거운 프로젝트는 Cubase에서 ASIO-Guard를 High로 설정해 보세요.",10,211,322);
        auto apply=add(L"BUTTON",L"적용",WS_GROUP|WS_TABSTOP|BS_DEFPUSHBUTTON,219,230,54,17,IDOK);
        add(L"BUTTON",L"취소",WS_TABSTOP|BS_PUSHBUTTON,278,230,54,17,IDCANCEL);
        if(!valid){EndDialog(dialog,-1);return TRUE;}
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
            for(int i=0;i<4;++i)
                if(IsDlgButtonChecked(dialog,kSize+i)==BST_CHECKED)panel->requested=blocks[i];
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

bool show_output_device_panel(HWND parent, const WasapiSharedRenderer& renderer, long active, long& choice, unsigned rate) {
    // The Cubase UI thread can already be in either COM apartment.
    const HRESULT init = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    if (FAILED(init) && init != RPC_E_CHANGED_MODE) return false;
    struct Uninit { HRESULT hr; ~Uninit() { if (SUCCEEDED(hr)) CoUninitialize(); } } guard{init};
    ComPtr<IMMDeviceEnumerator> enumerator;
    if (FAILED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr,
                                CLSCTX_INPROC_SERVER, IID_PPV_ARGS(enumerator.GetAddressOf()))))
        return false;
    Panel panel{enumerator.Get(),renderer,configured_output_device_id(),{},active,choice,rate};
    choice=0;
    // No .rc resource or activation context is needed for this dialog.
    struct alignas(DWORD) Template {
        DLGTEMPLATE dialog{WS_CAPTION | WS_POPUP | WS_SYSMENU | DS_MODALFRAME | DS_CENTER, 0, 0, 0, 0, 342, 256};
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
