// Test experimental DLL factory without writing any registry keys.
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <Windows.h>
#include <objbase.h>
#include <iasiodrv.h>
#include <cstdio>
#include <cstdlib>
using GetFactory = HRESULT (STDAPICALLTYPE*)(REFCLSID,REFIID,LPVOID*);
using CanUnload = HRESULT (STDAPICALLTYPE*)(void);
constexpr CLSID kCLSID{0x6fa63f59,0xa581,0x4d9a,{0xb8,0xcb,0x73,0xc3,0xbd,0x3a,0x6d,0x46}};
int wmain(int count,wchar_t** args) {
    if(count!=2 && count!=3) {std::puts("Usage: modern_asio_preflight path-to-ModernSharedASIO.dll");return 2;}
    HRESULT init=CoInitializeEx(nullptr,COINIT_MULTITHREADED);
    if(FAILED(init)&&init!=RPC_E_CHANGED_MODE){std::printf("COM init: 0x%08lx\n",static_cast<unsigned long>(init));return 1;}
    auto module=LoadLibraryW(args[1]);
    if(!module){std::printf("DLL load failed: %lu\n",GetLastError());if(SUCCEEDED(init))CoUninitialize();return 1;}
    auto get=reinterpret_cast<GetFactory>(GetProcAddress(module,"DllGetClassObject"));
    auto can_unload=reinterpret_cast<CanUnload>(GetProcAddress(module,"DllCanUnloadNow"));
    const auto register_export=GetProcAddress(module,"DllRegisterServer");
    const auto unregister_export=GetProcAddress(module,"DllUnregisterServer");
    if(!get||!can_unload||!register_export||!unregister_export) {
        std::printf("Missing required DLL exports: factory=%d unload=%d register=%d unregister=%d\n",
                    get!=nullptr,can_unload!=nullptr,register_export!=nullptr,unregister_export!=nullptr);
        // Registration entrypoints are inspected by name, NEVER invoked.
        FreeLibrary(module);
        if(SUCCEEDED(init))CoUninitialize();
        return 1;
    }
    std::puts("All four COM DLL exports found; no registry changes.");
    IClassFactory* factory=nullptr;
    HRESULT hr=get?get(kCLSID,IID_IClassFactory,reinterpret_cast<void**>(&factory)):E_NOINTERFACE;
    IASIO* asio=nullptr;
    if(SUCCEEDED(hr))hr=factory->CreateInstance(nullptr,kCLSID,reinterpret_cast<void**>(&asio));
    if(SUCCEEDED(hr)) {
        char name[32]{};
        asio->getDriverName(name);
        long input=-1,output=-1;
        auto channel_status=asio->getChannels(&input,&output);
        const auto output_ready_status=asio->outputReady();
        std::printf("COM OK: %s v%ld; channel query=%ld in=%ld out=%ld; outputReady=%ld\n",
                    name,asio->getDriverVersion(),static_cast<long>(channel_status),
                    input,output,static_cast<long>(output_ready_status));
        // This renderer has no asynchronous outputReady handshake. A false
        // ASE_OK declaration tells Cubase it may finish host DSP asynchronously,
        // while the driver already copied the buffers. Guard the contract.
        long low=0,high=0,block=0,step=0;
        if(channel_status!=ASE_OK || input!=0 || output!=2 ||
           asio->getBufferSize(&low,&high,&block,&step)!=ASE_OK ||
           low!=128 || high!=1024 || step!=-1 ||
           (block!=128 && block!=256 && block!=512 && block!=1024) ||
           (count==3 && block!=_wtol(args[2])) ||
           asio->getDriverVersion()!=0x0502 || can_unload()!=S_FALSE) {
            std::puts("COM channel, lifetime, version or negotiated block contract failed.");
            hr=E_FAIL;
        }
        if(output_ready_status!=ASE_NotPresent) {
            std::puts("COM preflight FAILED: unsupported ASIOOutputReady must be ASE_NotPresent");
            hr=E_FAIL;
        }
        asio->Release();
    } else std::printf("COM factory FAILED: 0x%08lx\n",static_cast<unsigned long>(hr));
    if(factory)factory->Release();
    if(can_unload()!=S_OK)hr=E_FAIL;
    FreeLibrary(module);
    if(SUCCEEDED(init))CoUninitialize();
    return SUCCEEDED(hr)?0:1;
}
#endif
