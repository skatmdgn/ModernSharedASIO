// Run the real producer with a synthetic ASIO host and a memory sink.
// No physical audio endpoint, registration or registry writes required.
#include "../src/asio_com_driver.cpp"
#include <cstdlib>
#define REQUIRE(x) do {if(!(x)){std::fprintf(stderr,"line %d: %s\n",__LINE__,#x);std::abort();}}while(false)
namespace {
ASIOBufferInfo channels[2]{};
long block=0, count=0, resets=0;
long notices=0;
long host_message(long selector,long value,void*,double*){
    if(selector==kAsioSelectorSupported)return value==kAsioLatenciesChanged;
    if(selector==kAsioLatenciesChanged){++notices;return 1;}
    if(selector!=kAsioResetRequest)return 0;
    ++resets;
    return 1;
}
void host_fill(long half,ASIOBool){
    REQUIRE(half==(count&1));
    ++count;
    for(int c=0;c<2;++c){
        auto* plane=static_cast<float*>(channels[c].buffers[half]);
        for(long i=0;i<block;++i)plane[i]=(c?-1.f:1.f)*float(count*1024+i)/131072.f;
    }
}
// Mimic a host whose previous half becomes available only at the next
// callback. This is intentionally different from the immediate writer above.
void delayed_fill(long half,ASIOBool) {
    REQUIRE(half==(count&1));
    if(count){
        for(int c=0;c<2;++c){
            auto* data=static_cast<float*>(channels[c].buffers[1-half]);
            for(long i=0;i<block;++i)data[i]=(c?-1.f:1.f)*float(count*1024+i)/131072.f;
        }
    }
    ++count;
}
struct TestHost {
    static void threaded(unsigned rate,long size,bool deferred){
        Driver d;
        d.initialized_=true;d.rate_=rate;
        block=size;count=0;
        ASIOCallbacks cb{};
        cb.bufferSwitch=deferred?delayed_fill:host_fill;
        channels[1].channelNum=1;
        REQUIRE(d.createBuffers(channels,2,size,&cb)==ASE_OK);
        d.queue_target_frames_=modern_asio::session_target(size,rate,2);
        d.producer_stop_event_=CreateEventW(nullptr,TRUE,FALSE,nullptr);
        d.producer_wake_event_=CreateEventW(nullptr,FALSE,FALSE,nullptr);
        REQUIRE(d.producer_stop_event_ && d.producer_wake_event_);
        d.producer_thread_=std::thread([&]{d.producer_loop();});
        unsigned read=0;
        const unsigned period=rate/100;
        const auto deadline=GetTickCount64()+5000;
        for(unsigned event=0;event<12;++event){
            REQUIRE(Driver::request_audio(&d));
            while(d.fifo_.available_frames()<period){
                REQUIRE(GetTickCount64()<deadline);
                Sleep(1);
            }
            float data[960]{};
            REQUIRE(d.fifo_.pop(data,period)==period);
            for(unsigned i=0;i<period;++i,++read){
                const auto which=read/size;
                const auto value=which?float(which*1024+read%size)/131072.f:0.f;
                REQUIRE(data[2*i]==value && data[2*i+1]==-value);
            }
        }
        d.stop_producer();
        REQUIRE(d.callback_count_.load()>0);
        REQUIRE(d.paced_ && d.short_intervals_==0);
        REQUIRE(d.callback_errors_.load()==0);
        REQUIRE(d.disposeBuffers()==ASE_OK);
    }
    static void run(unsigned rate){
        Driver d;
        d.initialized_=true; d.rate_=rate;
        ASIOCallbacks cb{};
        cb.bufferSwitch=host_fill;
        cb.asioMessage=host_message;
        channels[1].channelNum=1;
        REQUIRE(d.createBuffers(channels,2,300,&cb)==ASE_InvalidParameter);
        long sizes[]={512,128,256,1024,128,512};
        for(auto n:sizes){
            block=n; count=0;
            REQUIRE(d.createBuffers(channels,2,n,&cb)==ASE_OK);
            REQUIRE(d.frames_==n);
            const long next=n==128?1024:128;
            int before=resets;
            REQUIRE(d.request_block(next) && resets==before+1);
            REQUIRE(d.frames_==n);
            long low,high,pref,step;
            REQUIRE(d.getBufferSize(&low,&high,&pref,&step)==ASE_OK);
            REQUIRE(low==128 && high==1024 && step==-1 && pref==next);
            const auto prior=notices;
            d.latency_notice_.store(true);
            float out[2048]{};
            for(long j=0;j<64;++j){
                REQUIRE(d.produce_one_block());
                REQUIRE(notices==prior+1);
                modern_asio::AsioBlockStamp observed{};
                REQUIRE(d.callback_stamp_.read(observed));
                REQUIRE(observed.frame==j*n);
                REQUIRE(d.fifo_.pop(out,n)==static_cast<std::size_t>(n));
                for(long i=0;i<n;++i){
                    const float expected=j?float(j*1024+i)/131072.f:0.f;
                    REQUIRE(out[2*i]==expected && out[2*i+1]==-expected);
                }
                REQUIRE(d.callback_timeline_.current()==(j+1)*n);
            }
            // A second start without dispose/create must not replay the last half.
            d.reset_audio_stopped();
            count=0;
            d.buffer_index_=0;
            REQUIRE(d.produce_one_block());
            REQUIRE(d.fifo_.pop(out,n)==static_cast<std::size_t>(n));
            for(long i=0;i<2*n;++i)REQUIRE(out[i]==0.f);
            REQUIRE(d.disposeBuffers()==ASE_OK);
        }
        cb.asioMessage=nullptr;
        REQUIRE(d.createBuffers(channels,2,512,&cb)==ASE_OK);
        REQUIRE(!d.request_block(256) && d.frames_==512);
        REQUIRE(d.disposeBuffers()==ASE_OK);
    }
};
}
// CI only. Drive the real control panel, then cancel without writing preferences.
namespace {
unsigned panel_rate=0;
bool inspected=false;
int attempts=0;
BOOL CALLBACK inspect_panel(HWND dlg,LPARAM) {
    if(!IsWindowVisible(dlg) || !GetDlgItem(dlg,101) || !GetDlgItem(dlg,113))return TRUE;
    REQUIRE(IsDlgButtonChecked(dlg,112)==BST_CHECKED);
    const wchar_t* slow[]={L"2.90 ms",L"5.80 ms",L"11.61 ms",L"23.22 ms"};
    const wchar_t* fast[]={L"2.67 ms",L"5.33 ms",L"10.67 ms",L"21.33 ms"};
    for(int i=0;i<4;++i){
        REQUIRE(FindWindowExW(dlg,nullptr,L"Static",panel_rate==44100?slow[i]:fast[i]));
        SendDlgItemMessageW(dlg,110+i,BM_CLICK,0,0);
        for(int j=0;j<4;++j)
            REQUIRE(IsDlgButtonChecked(dlg,110+j)==(i==j?BST_CHECKED:BST_UNCHECKED));
    }
    inspected=true;
    PostMessageW(dlg,WM_COMMAND,IDCANCEL,0);
    return FALSE;
}
void CALLBACK on_timer(HWND,UINT,UINT_PTR,DWORD) {
    REQUIRE(++attempts<100);
    if(!inspected)EnumThreadWindows(GetCurrentThreadId(),inspect_panel,0);
}
void test_panel() {
    modern_asio::SpscStereoRing ring(4096);
    modern_asio::WasapiSharedRenderer renderer(ring);
    for(unsigned rate:{44100u,48000u}){
        panel_rate=rate;
        inspected=false;
        attempts=0;
        long choice=512;
        const auto timer=SetTimer(nullptr,0,100,on_timer);
        REQUIRE(timer);
        REQUIRE(modern_asio::show_output_device_panel(nullptr,renderer,512,choice,rate));
        KillTimer(nullptr,timer);
        REQUIRE(inspected && choice==0);
    }
}
}
int main(int argc,char** argv){
    if(argc==2 && std::string(argv[1])=="--panel"){test_panel();return 0;}

    for(auto rate:{44100u,48000u}){
        TestHost::run(rate);
        for(auto n:{128L,256L})for(bool late:{false,true})
            TestHost::threaded(rate,n,late);
    }
}
