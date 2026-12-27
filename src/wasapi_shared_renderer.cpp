#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include "modern_asio/wasapi_shared_renderer.hpp"
#include "modern_asio/period_policy.hpp"
#include "modern_asio/callback_pacing.hpp"
#include "modern_asio/engine_demand.hpp"
#include "modern_asio/float32_output_transfer.hpp"
#include "modern_asio/output_endpoint.hpp"
#include "modern_asio/output_policy.hpp"
#include <audioclient.h>
#include <avrt.h>
#include <cmath>
#include <cstring>
#include <ks.h>
#include <ksmedia.h>
#include <mmdeviceapi.h>
#include <mmreg.h>
#include <wrl/client.h>
#include <vector>
#include <algorithm>
#include <limits>

using Microsoft::WRL::ComPtr;
namespace modern_asio {
namespace {
struct CoInit {
    HRESULT hr{CoInitializeEx(nullptr, COINIT_MULTITHREADED)};
    ~CoInit() { if (SUCCEEDED(hr)) CoUninitialize(); }
};
struct CoTaskFormat {
    WAVEFORMATEX* value{nullptr};
    ~CoTaskFormat() { CoTaskMemFree(value); }
};
struct HandleOwner {
    HANDLE value{nullptr};
    ~HandleOwner() { if (value) CloseHandle(value); }
};
struct MmcssOwner {
    HANDLE value{nullptr};
    ~MmcssOwner() { if (value) AvRevertMmThreadCharacteristics(value); }
};
struct ClientStopOwner {
    IAudioClient* client{nullptr};
    ~ClientStopOwner() { if (client) client->Stop(); }
};

enum class Kind { float32, pcm16, pcm24, pcm32, unsupported };
struct FormatDesc {
    Kind kind{Kind::unsupported};
    unsigned valid_bits{0};
    unsigned channels{0};
    unsigned sample_bytes{0};
    unsigned block_align{0};
};
FormatDesc describe(const WAVEFORMATEX* wave) noexcept {
    FormatDesc f{};
    if (!wave || wave->nChannels == 0 || wave->nChannels > 8 ||
        wave->nSamplesPerSec == 0) return f;
    WORD tag = wave->wFormatTag;
    unsigned valid_bits = wave->wBitsPerSample;
    if (tag == WAVE_FORMAT_EXTENSIBLE) {
        if (wave->cbSize < 22) return f;
        const auto* extended = reinterpret_cast<const WAVEFORMATEXTENSIBLE*>(wave);
        if (IsEqualGUID(extended->SubFormat, KSDATAFORMAT_SUBTYPE_IEEE_FLOAT))
            tag = WAVE_FORMAT_IEEE_FLOAT;
        else if (IsEqualGUID(extended->SubFormat, KSDATAFORMAT_SUBTYPE_PCM))
            tag = WAVE_FORMAT_PCM;
        else return f;
        if (extended->Samples.wValidBitsPerSample) valid_bits = extended->Samples.wValidBitsPerSample;
    }
    if (wave->wBitsPerSample % 8 != 0 || wave->wBitsPerSample == 0) return f;
    const unsigned bytes = wave->wBitsPerSample / 8;
    if (wave->nBlockAlign != wave->nChannels * bytes) return f;
    f.channels = wave->nChannels;
    f.block_align = wave->nBlockAlign;
    f.sample_bytes = bytes;
    f.valid_bits = valid_bits;
    if (tag == WAVE_FORMAT_IEEE_FLOAT && bytes == 4 && valid_bits == 32) f.kind = Kind::float32;
    if (tag == WAVE_FORMAT_PCM && bytes == 2 && valid_bits == 16) f.kind = Kind::pcm16;
    if (tag == WAVE_FORMAT_PCM && bytes == 3 && valid_bits == 24) f.kind = Kind::pcm24;
    if (tag == WAVE_FORMAT_PCM && bytes == 4 && (valid_bits == 24 || valid_bits == 32)) f.kind = Kind::pcm32;
    return f;
}
void convert(float const* input, BYTE* dst, UINT32 frames, const FormatDesc& f) noexcept {
    if (f.kind == Kind::float32 && f.channels == 2) {
        std::memcpy(dst, input, static_cast<std::size_t>(frames) * 2 * sizeof(float));
        return;
    }
    // Extra physical output channels stay silent; stereo is not blindly duplicated.
    for (UINT32 frame = 0; frame < frames; ++frame) {
        for (unsigned c = 0; c < f.channels; ++c) {
            float sample = c < 2 ? input[2 * frame + c] : 0.0f;
            if (!std::isfinite(sample)) sample = 0.0f;
            sample = std::clamp(sample, -1.0f, 1.0f);
            BYTE* out = dst + static_cast<std::size_t>(frame) * f.block_align + c * f.sample_bytes;
            if (f.kind == Kind::float32) {
                std::memcpy(out, &sample, sizeof(sample));
            } else if (f.kind == Kind::pcm16) {
                const auto v = static_cast<std::int16_t>(std::lround(sample * (sample < 0 ? 32768.0f : 32767.0f)));
                std::memcpy(out, &v, sizeof(v));
            } else if (f.kind == Kind::pcm24) {
                const auto v = static_cast<std::int32_t>(std::llround(static_cast<double>(sample) *
                    (sample < 0 ? 8388608.0 : 8388607.0)));
                out[0] = static_cast<BYTE>(v);
                out[1] = static_cast<BYTE>(v >> 8);
                out[2] = static_cast<BYTE>(v >> 16);
            } else if (f.kind == Kind::pcm32) {
                // With 24 valid bits in 32-bit PCM, the low byte is padding.
                const double neg = f.valid_bits == 24 ? 8388608.0 : 2147483648.0;
                const double pos = f.valid_bits == 24 ? 8388607.0 : 2147483647.0;
                const auto raw = std::llround(static_cast<double>(sample) *
                                              (sample < 0 ? neg : pos));
                const auto value = static_cast<std::int32_t>(
                    raw * (f.valid_bits == 24 ? 256LL : 1LL));
                std::memcpy(out, &value, sizeof(value));
            }
        }
    }
}
} // namespace

HRESULT WasapiSharedRenderer::start(std::uint32_t target_period_ms,
                                    std::uint32_t expected_sample_rate, bool default_only) {
    if (target_period_ms > 20) return E_INVALIDARG;
    if (thread_.joinable()) return HRESULT_FROM_WIN32(ERROR_ALREADY_EXISTS);
    stop_event_ = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    if (!stop_event_) return HRESULT_FROM_WIN32(GetLastError());
    {
        std::lock_guard lock(mutex_);
        ready_ = false;
        init_result_ = E_UNEXPECTED;
        info_ = {};
        opened_output_id_.clear();
    }
    stream_running_.store(false, std::memory_order_release);
    signal_tick_.store(0);
    render_events_.store(0);
    underrun_frames_.store(0);
    errors_.store(0);
    producer_failures_.store(0);
    clock_reads_.store(0);
    clock_device_position_.store(0);
    clock_qpc_100ns_.store(0);
    clock_frequency_.store(0);
    submitted_frames_.store(0);
    native_direct_frames_.store(0);
    underrun_tracker_.reset_stopped();
    render_queue_tracker_.reset_stopped();
    last_stream_hresult_.store(S_OK);
    coherent_clock_.reset_stopped();
    timing_.reset_stream();
    try {
        thread_ = std::thread([this, target_period_ms, expected_sample_rate, default_only] {
            thread_main(target_period_ms, expected_sample_rate, default_only);
        });
    } catch (...) {
        CloseHandle(stop_event_);
        stop_event_ = nullptr;
        return E_OUTOFMEMORY;
    }
    std::unique_lock lock(mutex_);
    ready_cv_.wait(lock, [this]{return ready_;});
    const HRESULT hr = init_result_;
    lock.unlock();
    if (FAILED(hr)) stop();
    return hr;
}

bool WasapiSharedRenderer::on_render_thread() const noexcept {
    return thread_.joinable() && thread_.get_id() == std::this_thread::get_id();
}
void WasapiSharedRenderer::stop() noexcept {
    // The worker cannot join itself. On the render worker, only signal shutdown
    // and let the owning control thread perform the later join and cleanup.
    if (stop_event_) SetEvent(stop_event_);
    if (on_render_thread()) return;
    if (thread_.joinable()) thread_.join();
    if (stop_event_) { CloseHandle(stop_event_); stop_event_ = nullptr; }
    stream_running_.store(false, std::memory_order_release);
}
std::wstring WasapiSharedRenderer::opened_output_id() const {
    std::lock_guard lock(mutex_);
    return opened_output_id_;
}
OutputInfo WasapiSharedRenderer::device_info() const noexcept {
    std::lock_guard lock(mutex_);
    return info_;
}
OutputStats WasapiSharedRenderer::stats() const noexcept {
    const auto underrun=underrun_tracker_.snapshot();
    const auto queued=render_queue_tracker_.snapshot();
    return {render_events_.load(), underrun_frames_.load(), errors_.load(),
            producer_failures_.load(),clock_reads_.load(),clock_device_position_.load(),
            clock_qpc_100ns_.load(),clock_frequency_.load(),
            submitted_frames_.load(),native_direct_frames_.load(),
            underrun.events,underrun.max_missing_frames,underrun.first_event,
            queued.samples,queued.minimum_frames,queued.maximum_frames,
            queued.below_demand_events,queued.first_below_demand_event,
            last_stream_hresult_.load()};
}
bool WasapiSharedRenderer::read_clock_observation(ClockObservation& out) const noexcept {
    return coherent_clock_.read(out);
}
void WasapiSharedRenderer::publish_initialized(HRESULT hr, OutputInfo info,
                                               const std::wstring& output_id) noexcept {
    {
        std::lock_guard lock(mutex_);
        init_result_ = hr;
        info_ = info;
        opened_output_id_ = output_id;
        ready_ = true;
    }
    ready_cv_.notify_one();
}
void WasapiSharedRenderer::thread_main(std::uint32_t target_ms,
                                      std::uint32_t expected_sample_rate, bool default_only) noexcept {
    CoInit com;
    if (FAILED(com.hr)) { publish_initialized(com.hr); return; }
    ComPtr<IMMDeviceEnumerator> devices;
    HRESULT hr = CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_INPROC_SERVER,
                                  IID_PPV_ARGS(devices.GetAddressOf()));
    if (FAILED(hr)) { publish_initialized(hr); return; }
    ComPtr<IMMDevice> endpoint;
    std::wstring output_id;
    hr = resolve_output_endpoint(devices.Get(), endpoint.GetAddressOf(),
                                 output_id, expected_sample_rate, default_only);
    if (FAILED(hr)) { publish_initialized(hr); return; }
    ComPtr<IAudioClient> client;
    hr = endpoint->Activate(__uuidof(IAudioClient), CLSCTX_INPROC_SERVER,
                            nullptr, reinterpret_cast<void**>(client.GetAddressOf()));
    if (FAILED(hr)) { publish_initialized(hr); return; }
    CoTaskFormat mix;
    hr = client->GetMixFormat(&mix.value);
    if (FAILED(hr)) { publish_initialized(hr); return; }
    // Recheck the actual format. A Windows format change can race the probe.
    if (!mix.value) { publish_initialized(E_UNEXPECTED); return; }
    const auto mix_rate = mix.value->nSamplesPerSec;
    const auto path = output_path(expected_sample_rate, mix_rate, mix.value->nChannels);
    if (path == OutputPath::unavailable) {
        publish_initialized(AUDCLNT_E_UNSUPPORTED_FORMAT); return;
    }
    const bool convert_rate = path == OutputPath::shared_src;
    if (convert_rate) {
        // Keep the client and FIFO in session frames. Windows converts to mix_rate.
        mix.value->nSamplesPerSec = expected_sample_rate;
        mix.value->nAvgBytesPerSec = expected_sample_rate * mix.value->nBlockAlign;
    }
    const auto fmt = describe(mix.value);
    if (fmt.kind == Kind::unsupported) { publish_initialized(AUDCLNT_E_UNSUPPORTED_FORMAT); return; }

    OutputInfo info{};
    info.sample_rate = mix.value->nSamplesPerSec;
    info.mix_rate = mix_rate;
    info.channels = mix.value->nChannels;
    ComPtr<IAudioClient3> modern;
    if (!convert_rate && SUCCEEDED(client.As(&modern))) {
        UINT32 d=0, f=0, min=0, max=0;
        if (SUCCEEDED(modern->GetSharedModeEnginePeriod(mix.value, &d, &f, &min, &max))) {
            const auto period = choose_shared_period({d,f,min,max}, info.sample_rate, target_ms);
            if (period && SUCCEEDED(modern->InitializeSharedAudioStream(
                AUDCLNT_STREAMFLAGS_EVENTCALLBACK, period, mix.value, nullptr))) {
                info.iaudio_client3 = true;
                info.period_frames = period;
            }
        }
    }
    if (!info.iaudio_client3) {
        // Re-activate a fresh IAudioClient; an earlier init could have changed state.
        modern.Reset();
        client.Reset();
        hr = endpoint->Activate(__uuidof(IAudioClient), CLSCTX_INPROC_SERVER,
                                nullptr, reinterpret_cast<void**>(client.GetAddressOf()));
        if (FAILED(hr)) { publish_initialized(hr); return; }
        DWORD flags = AUDCLNT_STREAMFLAGS_EVENTCALLBACK;
        if (convert_rate)
            flags |= AUDCLNT_STREAMFLAGS_AUTOCONVERTPCM | AUDCLNT_STREAMFLAGS_SRC_DEFAULT_QUALITY;
        hr = client->Initialize(AUDCLNT_SHAREMODE_SHARED, flags,
                                0, 0, mix.value, nullptr);
        if (FAILED(hr)) { publish_initialized(hr); return; }
    }

    hr = client->GetBufferSize(&info.buffer_frames);
    if (FAILED(hr) || info.buffer_frames == 0) {
        publish_initialized(FAILED(hr) ? hr : E_FAIL); return;
    }
    REFERENCE_TIME duration=0;
    if (SUCCEEDED(client->GetDevicePeriod(&duration,nullptr)) && duration>0 && duration<=1000000)
        info.default_period_frames=static_cast<unsigned>((duration*info.sample_rate+9999999)/10000000);
    REFERENCE_TIME latency = 0;
    if (SUCCEEDED(client->GetStreamLatency(&latency)) && latency > 0)
        info.stream_latency_100ns = static_cast<std::uint64_t>(latency);
    HandleOwner audio_event{CreateEventW(nullptr, FALSE, FALSE, nullptr)};
    if (!audio_event.value) { publish_initialized(HRESULT_FROM_WIN32(GetLastError())); return; }
    hr = client->SetEventHandle(audio_event.value);
    if (FAILED(hr)) { publish_initialized(hr); return; }
    ComPtr<IAudioRenderClient> render;
    hr = client->GetService(IID_PPV_ARGS(render.GetAddressOf()));
    if (FAILED(hr)) { publish_initialized(hr); return; }
    // Clock telemetry is optional; output still works without IAudioClock.
    ComPtr<IAudioClock> audio_clock;
    UINT64 hardware_frequency = 0;
    if (SUCCEEDED(client->GetService(IID_PPV_ARGS(audio_clock.GetAddressOf())))) {
        if (FAILED(audio_clock->GetFrequency(&hardware_frequency)) || !hardware_frequency)
            audio_clock.Reset();
    }
    clock_frequency_.store(hardware_frequency, std::memory_order_relaxed);
    unsigned clock_sample_counter = 0;
    // Async Cubase + stereo IEEE float32 can write directly to WASAPI.
    // Other formats and synchronous diagnostic clients keep the old staging
    // path (so no host callback is invoked while holding a WASAPI buffer).
    const bool native_direct=asynchronous_source_ &&
        fmt.kind==Kind::float32 && fmt.channels==2;
    std::vector<float> scratch;
    if(!native_direct) {
        try { scratch.resize(static_cast<std::size_t>(info.buffer_frames)*2); }
        catch (...) { publish_initialized(E_OUTOFMEMORY); return; }
    }

    // Startup priming must not synchronously call the Cubase host.
    StartupFill startup;
    auto render_available = [&](bool allow_host_callback) -> HRESULT {
        UINT32 padding = 0;
        auto result = client->GetCurrentPadding(&padding);
        if (FAILED(result)) return result;
        if (padding > info.buffer_frames) return E_UNEXPECTED;
        const UINT32 frames = info.buffer_frames - padding;
        if (!frames) return S_OK;
        const bool defer=allow_host_callback && asynchronous_source_ &&
            startup.defer(queue_.available_frames(),frames,source_block_frames_,info.sample_rate);
        if (!allow_host_callback || defer) {
            // The producer survives live handoff. Never drain it before Start succeeds.
            BYTE* silent = nullptr;
            result = render->GetBuffer(frames, &silent);
            if (FAILED(result)) return result;
            result=render->ReleaseBuffer(frames,AUDCLNT_BUFFERFLAGS_SILENT);
            // Endpoint positions include priming silence. FIFO positions do not.
            if(SUCCEEDED(result))submitted_frames_.fetch_add(frames,std::memory_order_relaxed);
            return result;
        }
        if(asynchronous_source_) {
            // A sampled queue snapshot, not a measurement of physical latency.
            render_queue_tracker_.observe(queue_.available_frames(),frames,
                render_events_.load(std::memory_order_relaxed));
        }
        // Device position units are clock-frequency ticks; QPC is 100ns.
        unsigned observed_delay=0;
        if (audio_clock && (++clock_sample_counter % 7u) == 0u) {
            UINT64 ticks = 0, qpc100ns = 0;
            if (audio_clock->GetPosition(&ticks, &qpc100ns)==S_OK && qpc100ns!=0) {
                clock_device_position_.store(ticks, std::memory_order_relaxed);
                clock_qpc_100ns_.store(qpc100ns, std::memory_order_relaxed);
                coherent_clock_.publish({ticks,hardware_frequency,qpc100ns});
                clock_reads_.fetch_add(1, std::memory_order_relaxed);
                if(asynchronous_source_ && clock_sample_counter>32 && queue_.available_frames()>=frames)
                    observed_delay=timing_.measure(queue_.consumer_cursor(),source_block_frames_,
                        {ticks,hardware_frequency,qpc100ns},
                        submitted_frames_.load(std::memory_order_relaxed),info.sample_rate);
            }
        }
        // In both async paths acquire the device buffer before consuming
        // queued PCM. If GetBuffer fails no audio is lost from the FIFO.
        BYTE* dest=nullptr;
        if(asynchronous_source_) {
            result=render->GetBuffer(frames,&dest);
            if(FAILED(result))return result;
        }
        // The producer remains paced by actual WASAPI device demand.
        UINT32 remaining = frames;
        UINT32 offset = 0;
        std::uint64_t missing_this_event=0;
        const auto capacity = static_cast<UINT32>(
            std::min<std::size_t>(queue_.capacity_frames(), UINT32_MAX));
        while (remaining) {
            const auto batch = std::min(remaining, capacity);
            if (!asynchronous_source_) {
                // Legacy/synchronous mode: useful for simple diagnostics only.
                const auto demand = fulfill_audio_demand(
                    queue_, batch, source_block_frames_, source_, source_context_,
                    allow_host_callback);
                if (demand.stalled)
                    producer_failures_.fetch_add(1,std::memory_order_relaxed);
            }
            // Async source: NEVER call the Cubase DSP callback on this worker.
            const auto got = native_direct
                ? fill_native_stereo_float32(
                      queue_,reinterpret_cast<float*>(dest)+
                          static_cast<std::size_t>(offset)*2,batch).copied_frames
                : queue_.pop(scratch.data()+static_cast<std::size_t>(offset)*2,batch);
            if(got<batch) {
                if(!native_direct)
                    std::memset(scratch.data()+
                                    (static_cast<std::size_t>(offset)+got)*2,
                                0,static_cast<std::size_t>(batch-got)*2*sizeof(float));
                // Initial startup silence is intentional, not a device underrun.
                if(allow_host_callback) {
                    underrun_frames_.fetch_add(batch-got,std::memory_order_relaxed);
                    missing_this_event+=batch-got;
                }
            }
            offset += batch;
            remaining -= batch;
        }
        if(missing_this_event)
            underrun_tracker_.record(missing_this_event,
                render_events_.load(std::memory_order_relaxed));
        if(!native_direct) {
            if(!asynchronous_source_)result=render->GetBuffer(frames,&dest);
            if(FAILED(result))return result;
            convert(scratch.data(),dest,frames,fmt);
        }
        // Sample PCM before ReleaseBuffer. Do not dereference dest afterwards.
        bool signal=false;
        if(asynchronous_source_){
            const float* pcm=native_direct?reinterpret_cast<const float*>(dest):scratch.data();
            for(std::size_t i=0;i<static_cast<std::size_t>(frames)*2;++i){
                if(std::fabs(pcm[i])>1e-6f){signal=true;break;}
            }
        }
        const auto release_hr=render->ReleaseBuffer(frames,0);
        if(SUCCEEDED(release_hr)) {
            if(!missing_this_event)timing_.record(observed_delay);
            else timing_.reset_stream();
            if(signal)signal_tick_.store(GetTickCount64(),std::memory_order_relaxed);
            submitted_frames_.fetch_add(frames,std::memory_order_relaxed);
            if(native_direct)
                native_direct_frames_.fetch_add(frames,std::memory_order_relaxed);
        }
        // After release, wake the separate producer for upcoming event(s).
        // On the WASAPI worker this performs only SetEvent, never host DSP.
        if (SUCCEEDED(release_hr) && allow_host_callback && asynchronous_source_ &&
            source_ && !source_(source_context_))
            producer_failures_.fetch_add(1,std::memory_order_relaxed);
        return release_hr;
    };

    // Apply MMCSS before any host callback on the pre-roll path.
    DWORD avrt_index = 0;
    MmcssOwner mmcss{AvSetMmThreadCharacteristicsW(L"Pro Audio", &avrt_index)};
    if (!mmcss.value) mmcss.value = AvSetMmThreadCharacteristicsW(L"Audio", &avrt_index);
    if (mmcss.value) AvSetMmThreadPriority(mmcss.value, AVRT_PRIORITY_HIGH);
    hr = render_available(false); // prime WASAPI with silence; never call Cubase DSP
    if (FAILED(hr)) { publish_initialized(hr); return; }
    hr = client->Start();
    if (FAILED(hr)) { publish_initialized(hr); return; }
    ClientStopOwner stop_client{client.Get()};
    stream_running_.store(true, std::memory_order_release);
    // Signal the producer before the control thread builds its device monitor.
    if (asynchronous_source_ && source_ && !source_(source_context_))
        producer_failures_.fetch_add(1,std::memory_order_relaxed);
    publish_initialized(S_OK, info, output_id);

    HANDLE events[2]{stop_event_, audio_event.value};
    for (;;) {
        const DWORD wait = WaitForMultipleObjects(2, events, FALSE, 2000);
        if (wait == WAIT_OBJECT_0) break;
        if (wait == WAIT_OBJECT_0 + 1) {
            render_events_.fetch_add(1, std::memory_order_relaxed);
            hr = render_available(true);
            if (FAILED(hr)) {
                last_stream_hresult_.store(hr,std::memory_order_relaxed);
                errors_.fetch_add(1, std::memory_order_relaxed);
                break;
            }
        } else if (wait == WAIT_TIMEOUT) {
            last_stream_hresult_.store(HRESULT_FROM_WIN32(ERROR_TIMEOUT),std::memory_order_relaxed);
            errors_.fetch_add(1,std::memory_order_relaxed);
            break;
        } else {
            const auto error = wait==WAIT_FAILED
                ? HRESULT_FROM_WIN32(GetLastError()) : E_UNEXPECTED;
            last_stream_hresult_.store(error,std::memory_order_relaxed);
            errors_.fetch_add(1,std::memory_order_relaxed);
            break;
        }
    }
    stream_running_.store(false, std::memory_order_release);
    // Stop and all COM/handle teardown finish before thread exit.
}
} // namespace modern_asio
#endif
