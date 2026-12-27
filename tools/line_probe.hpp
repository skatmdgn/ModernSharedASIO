#pragma once
#include "modern_asio/loop_probe.hpp"
#include <mmdeviceapi.h>
#include <audioclient.h>
#include <wrl/client.h>
#include <cstdio>
// Optional test executable only. Nothing here is linked into the driver.
struct LineProbe {
    Microsoft::WRL::ComPtr<IAudioClient> client;
    Microsoft::WRL::ComPtr<IAudioCaptureClient> source;
    std::vector<modern_asio::CapturePoint> points;
    modern_asio::Pulse pulse{};
    std::array<std::uint64_t,12> triggers{};
    unsigned rate{}, repeat{}, emitted{};
    LARGE_INTEGER frequency{};
    bool running=false;
    ~LineProbe(){stop();}
    void stop(){
        if(running)client->Stop();
        running=false;
    }
    bool begin(unsigned hz,long block){
        if((hz!=44100 && hz!=48000) || !QueryPerformanceFrequency(&frequency))return false;
        std::puts("Use LINE OUT -> LINE IN. Set Windows default recording to Line In.\n"
                  "Disable monitoring and start at low level. This will use the default recording\n"
                  "input for six seconds, in memory only. Type YES to continue:");
        char answer[12]{};
        if(!std::fgets(answer,sizeof(answer),stdin) || std::strcmp(answer,"YES\n"))return false;
        Microsoft::WRL::ComPtr<IMMDeviceEnumerator> devs;
        Microsoft::WRL::ComPtr<IMMDevice> input;
        if(FAILED(CoCreateInstance(__uuidof(MMDeviceEnumerator),nullptr,CLSCTX_INPROC_SERVER,
                                   IID_PPV_ARGS(devs.GetAddressOf()))) ||
           FAILED(devs->GetDefaultAudioEndpoint(eCapture,eConsole,input.GetAddressOf())) ||
           FAILED(input->Activate(__uuidof(IAudioClient),CLSCTX_INPROC_SERVER,nullptr,
                  reinterpret_cast<void**>(client.GetAddressOf()))))return false;
        WAVEFORMATEX format{};
        format.wFormatTag=WAVE_FORMAT_IEEE_FLOAT;
        format.nChannels=2;
        format.wBitsPerSample=32;
        format.nBlockAlign=8;
        format.nSamplesPerSec=hz;
        format.nAvgBytesPerSec=hz*8;
        // No capture SRC. Reject unsupported rates instead of adding conversion delay.
        if(FAILED(client->Initialize(AUDCLNT_SHAREMODE_SHARED,0,1000000,0,&format,nullptr)) ||
           FAILED(client->GetService(IID_PPV_ARGS(source.GetAddressOf()))))return false;
        rate=hz;
        points.reserve(hz*8);
        pulse=modern_asio::make_pulse(rate);
        repeat=((hz*7/10+block-1)/block)*block;
        running=SUCCEEDED(client->Start());
        return running;
    }
    // Exactly one producer; trigger records are read only after IASIO::stop.
    void mark(){
        LARGE_INTEGER now{};
        QueryPerformanceCounter(&now);
        if(emitted<triggers.size())
            triggers[emitted++]=(now.QuadPart/frequency.QuadPart)*10000000ULL+
                (now.QuadPart%frequency.QuadPart)*10000000ULL/frequency.QuadPart;
    }
    bool collect(){
        const auto until=GetTickCount64()+6000;
        while(GetTickCount64()<until){
            BYTE* data=nullptr;
            UINT32 n=0;
            DWORD flags=0;
            UINT64 pos=0,stamp=0;
            const auto hr=source->GetBuffer(&data,&n,&flags,&pos,&stamp);
            if(hr==AUDCLNT_S_BUFFER_EMPTY){Sleep(2);continue;}
            if(FAILED(hr))return false;
            if(points.size()+n>points.capacity()){source->ReleaseBuffer(n);return false;}
            const bool valid=stamp && !(flags&(AUDCLNT_BUFFERFLAGS_TIMESTAMP_ERROR|
                                                AUDCLNT_BUFFERFLAGS_DATA_DISCONTINUITY));
            const auto* samples=reinterpret_cast<const float*>(data);
            for(UINT32 i=0;i<n;++i)
                points.push_back({!samples || (flags&AUDCLNT_BUFFERFLAGS_SILENT)?0.f:samples[i*2],
                                  valid?stamp+i*10000000ULL/rate:0ULL});
            if(FAILED(source->ReleaseBuffer(n)))return false;
        }
        stop();
        return true;
    }
    bool report(long reported){
        std::vector<double> times;
        for(unsigned i=0;i<emitted;++i){
            auto ms=modern_asio::detect_delay_ms(points,pulse,triggers[i],rate);
            if(ms>0)times.push_back(ms);
        }
        if(times.size()<5){std::puts("No reliable return. Check cable, input, levels and format.");return false;}
        std::sort(times.begin(),times.end());
        const double median=times[times.size()/2];
        std::printf("Line return median %.2f ms (%.2f .. %.2f ms, %u matches)\n"
                    "ASIO reported output %.2f ms. Return includes capture path uncertainty.\n"
                    "No physical offset was written. Do not use round-trip time as output latency.\n",
                    median,times.front(),times.back(),unsigned(times.size()),1000.0*reported/rate);
        if(times[times.size()-2]-times[1]>5.0){
            std::puts("Unstable return timing. Repeat under steady load.");
            return false;
        }
        return true;
    }
};
