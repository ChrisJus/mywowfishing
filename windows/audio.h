#pragma once
#include "core.h"
#include <windows.h>
#include <mmdeviceapi.h>
#include <audioclient.h>
#include <audiopolicy.h>
#include <wrl/client.h>
#include <algorithm>
#include <atomic>
#include <vector>

using Microsoft::WRL::ComPtr;

// MinGW 12 does not yet provide audioclientactivationparams.h.
// AUDIOCLIENT_ACTIVATION_PARAMS for PROCESS_LOOPBACK, including the process tree.
struct LoopbackParams {
    DWORD type = 1;
    DWORD pid;
    DWORD mode = 0;
};

class Activation final : public IActivateAudioInterfaceCompletionHandler {
    std::atomic<ULONG> refs{1};
    ComPtr<IUnknown> marshaler;
public:
    std::atomic<bool> ready{false};
    ComPtr<IAudioClient> client;
    LoopbackParams params;
    explicit Activation(DWORD pid) : params{1,pid,0} {
        CoCreateFreeThreadedMarshaler(this, &marshaler);
    }
    ULONG STDMETHODCALLTYPE AddRef() override { return ++refs; }
    ULONG STDMETHODCALLTYPE Release() override {
        ULONG n = --refs;
        if (!n) delete this;
        return n;
    }
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID iid, void** out) override {
        if (!out) return E_POINTER;
        *out = nullptr;
        if (iid == IID_IMarshal && marshaler) return marshaler->QueryInterface(iid, out);
        if (iid != IID_IUnknown && iid != __uuidof(IActivateAudioInterfaceCompletionHandler))
            return E_NOINTERFACE;
        *out = this;
        AddRef();
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE ActivateCompleted(IActivateAudioInterfaceAsyncOperation* op) override {
        HRESULT result = E_FAIL;
        ComPtr<IUnknown> object;
        if (SUCCEEDED(op->GetActivateResult(&result, &object)) && SUCCEEDED(result) && object)
            object.As(&client);
        ready.store(true);
        return S_OK;
    }
};

// IAudioMeterInformation from endpointvolume.h (forward declared by MinGW).
struct IAudioMeterInformation : IUnknown {
    virtual HRESULT STDMETHODCALLTYPE GetPeakValue(float*) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetMeteringChannelCount(UINT*) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetChannelsPeakValues(UINT, float*) = 0;
    virtual HRESULT STDMETHODCALLTYPE QueryHardwareSupport(DWORD*) = 0;
};

class Audio {
    ComPtr<Activation> activation;
    ComPtr<IActivateAudioInterfaceAsyncOperation> operation;
    ComPtr<IAudioClient> client;
    ComPtr<IAudioCaptureClient> capture;
    std::vector<ComPtr<IAudioMeterInformation>> meters;
    bool useSessionMeters(DWORD pid) {
        // Do not fall back to measuring the entire desktop.
        constexpr GUID meterIID{0xc02216f6,0x8c67,0x4b5b,{0x9d,0x00,0xd0,0x08,0xe7,0x3e,0x00,0x64}};
        ComPtr<IMMDeviceEnumerator> devices;
        ComPtr<IMMDeviceCollection> outputs;
        if (FAILED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL,
                                    IID_PPV_ARGS(&devices))) ||
            FAILED(devices->EnumAudioEndpoints(eRender, DEVICE_STATE_ACTIVE, &outputs))) return false;
        UINT count = 0;
        outputs->GetCount(&count);
        for (UINT i = 0; i < count; ++i) {
            ComPtr<IMMDevice> device;
            ComPtr<IAudioSessionManager2> manager;
            ComPtr<IAudioSessionEnumerator> sessions;
            if (FAILED(outputs->Item(i, &device)) ||
                FAILED(device->Activate(__uuidof(IAudioSessionManager2), CLSCTX_ALL, nullptr,
                                        reinterpret_cast<void**>(manager.GetAddressOf()))) ||
                FAILED(manager->GetSessionEnumerator(&sessions))) continue;
            int n = 0;
            sessions->GetCount(&n);
            for (int j = 0; j < n; ++j) {
                ComPtr<IAudioSessionControl> session;
                ComPtr<IAudioSessionControl2> control;
                ComPtr<IAudioMeterInformation> meter;
                DWORD owner = 0;
                AudioSessionState state;
                if (SUCCEEDED(sessions->GetSession(j, &session)) && SUCCEEDED(session.As(&control)) &&
                    control->GetProcessId(&owner) == S_OK && owner == pid &&
                    SUCCEEDED(control->GetState(&state)) && state != AudioSessionStateExpired &&
                    SUCCEEDED(control->QueryInterface(meterIID, reinterpret_cast<void**>(meter.GetAddressOf()))))
                    meters.push_back(meter);
            }
        }
        return !meters.empty();
    }

    bool startCapture() {
        client = activation->client;
        if (!client) return false;
        WAVEFORMATEX format{WAVE_FORMAT_PCM, 2, 44100, 176400, 4, 16, 0};
        return SUCCEEDED(client->Initialize(AUDCLNT_SHAREMODE_SHARED,
                    AUDCLNT_STREAMFLAGS_LOOPBACK | AUDCLNT_STREAMFLAGS_AUTOCONVERTPCM,
                    0, 0, &format, nullptr)) &&
               SUCCEEDED(client->GetService(IID_PPV_ARGS(&capture))) && SUCCEEDED(client->Start());
    }
public:
    void close() {
        if (client) client->Stop();
        capture.Reset();
        client.Reset();
        operation.Reset();
        activation.Reset();
        meters.clear();
    }
    void begin(DWORD pid) {
        activation.Attach(new Activation(pid));
        PROPVARIANT args{};
        args.vt = VT_BLOB;
        args.blob.cbSize = sizeof(LoopbackParams);
        args.blob.pBlobData = reinterpret_cast<BYTE*>(&activation->params);
        if (FAILED(ActivateAudioInterfaceAsync(L"VAD\\Process_Loopback", __uuidof(IAudioClient),
                                              &args, activation.Get(), &operation)))
            activation->ready.store(true);
    }
    bool pending() const { return activation && !activation->ready.load(); }
    bool finish(DWORD pid) {
        bool ok = startCapture();
        if (!ok) { close(); return useSessionMeters(pid); }
        return true;
    }
    bool isPeak() const { return !meters.empty(); }
    bool read(double& level) {
        level = 0;
        if (isPeak()) {
            bool ok = false;
            for (auto& m : meters) {
                float peak = 0;
                if (SUCCEEDED(m->GetPeakValue(&peak))) {
                    ok = true;
                    level = std::max(level, double(peak));
                }
            }
            return ok;
        }
        if (!capture) return false;
        for (int i = 0; i < 64; ++i) {
            BYTE* data = nullptr;
            UINT32 frames = 0;
            DWORD flags = 0;
            HRESULT hr = capture->GetBuffer(&data, &frames, &flags, nullptr, nullptr);
            if (hr == AUDCLNT_S_BUFFER_EMPTY) return true;
            if (FAILED(hr)) return false;
            if (data && !(flags & AUDCLNT_BUFFERFLAGS_SILENT))
                level = std::max(level, rms(reinterpret_cast<const int16_t*>(data), frames * 2));
            if (FAILED(capture->ReleaseBuffer(frames))) return false;
        }
        return true;
    }
};
