#include "JXBeatModel.h"

#if WITH_JX_BEAT_MODEL
#include <algorithm>
#include <bit>
#include <cmath>
#include <cstdio>

#ifdef JX_BEAT_STANDALONE
#define NOMINMAX
#include <windows.h>
#else
#include "CoreMinimal.h"
#include "Windows/WindowsHWrapper.h"
THIRD_PARTY_INCLUDES_START
#endif
#include "onnxruntime_c_api.h"
#ifndef JX_BEAT_STANDALONE
THIRD_PARTY_INCLUDES_END
#endif

namespace JXBeatModel
{
namespace
{
using std::vector;
constexpr int SampleRate=22050, Hop=441, FPS=50, Bands=128;
constexpr int Context=80, Chunk=1500, Core=Chunk-2*Context;

void Failure(const char* Message)
{
#ifdef JX_BEAT_STANDALONE
    std::fprintf(stderr,"Beat model: %s\n",Message);
#else
    UE_LOG(LogTemp,Warning,TEXT("JX_PULSE local beat model unavailable (%s), using spectral analysis"),UTF8_TO_TCHAR(Message));
#endif
}

// One pair of CPU sessions per import. No dependency on an editor subsystem
// or the rendering device. Release every object before unloading the DLL.
struct Runtime
{
    HMODULE Library=nullptr;
    const OrtApi* Api=nullptr;
    OrtEnv* Env=nullptr;
    OrtSessionOptions* Options=nullptr;
    OrtMemoryInfo* Memory=nullptr;
    OrtSession *Mel=nullptr, *Net=nullptr;
    ~Runtime()
    {
        if (Api)
        {
            if (Net) Api->ReleaseSession(Net);
            if (Mel) Api->ReleaseSession(Mel);
            if (Memory) Api->ReleaseMemoryInfo(Memory);
            if (Options) Api->ReleaseSessionOptions(Options);
            if (Env) Api->ReleaseEnv(Env);
        }
        if (Library) ::FreeLibrary(Library);
    }
    bool Ok(OrtStatus* Status) const
    {
        if (!Status) return true;
        Failure(Api->GetErrorMessage(Status));
        Api->ReleaseStatus(Status);
        return false;
    }
    bool Open(const Paths& Files)
    {
        Library=::LoadLibraryExW(Files.Runtime,nullptr,LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR|LOAD_LIBRARY_SEARCH_SYSTEM32);
        const auto Entry=Library ? std::bit_cast<decltype(&OrtGetApiBase)>(::GetProcAddress(Library,"OrtGetApiBase")) : nullptr;
        if (Entry) Api=Entry()->GetApi(ORT_API_VERSION);
        if (!Api) { Failure("ONNX Runtime CPU"); return false; }
        return Ok(Api->CreateEnv(ORT_LOGGING_LEVEL_ERROR,"JXBeat",&Env)) &&
            Ok(Api->CreateSessionOptions(&Options)) &&
            Ok(Api->SetIntraOpNumThreads(Options,2)) &&
            Ok(Api->SetInterOpNumThreads(Options,1)) &&
            Ok(Api->AddSessionConfigEntry(Options,"session.intra_op.allow_spinning","0")) &&
            Ok(Api->CreateCpuMemoryInfo(OrtArenaAllocator,OrtMemTypeDefault,&Memory)) &&
            Ok(Api->CreateSession(Env,Files.Frontend,Options,&Mel)) &&
            Ok(Api->CreateSession(Env,Files.Network,Options,&Net));
    }

    struct Tensors
    {
        const OrtApi* Api;
        OrtValue* V[5]{};
        ~Tensors() { for (OrtValue* X : V) if (X) Api->ReleaseValue(X); }
    };
    bool Data(OrtValue* Value, size_t Count, float*& Values) const
    {
        OrtTensorTypeAndShapeInfo* Info=nullptr;
        if (!Ok(Api->GetTensorTypeAndShape(Value,&Info))) return false;
        size_t Size=0;
        ONNXTensorElementDataType Type=ONNX_TENSOR_ELEMENT_DATA_TYPE_UNDEFINED;
        const bool Valid=Ok(Api->GetTensorShapeElementCount(Info,&Size)) &&
            Ok(Api->GetTensorElementType(Info,&Type)) && Size==Count && Type==ONNX_TENSOR_ELEMENT_DATA_TYPE_FLOAT;
        Api->ReleaseTensorTypeAndShapeInfo(Info);
        if (!Valid) { Failure("unexpected feature dimensions"); return false; }
        void* Ptr=nullptr;
        if (!Ok(Api->GetTensorMutableData(Value,&Ptr))) return false;
        Values=static_cast<float*>(Ptr);
        return true;
    }

    bool Run(vector<float>& Audio, int Frames, int Start, int End, float* Beat, float* Bar) const
    {
        Tensors Values{Api};
        const int64_t InShape[]={1,static_cast<int64_t>(Audio.size())};
        const int64_t MelShape[]={1,Frames,Bands};
        const char *In="audio", *Feature="mel", *Out[]={"beat_logits","downbeat_logits"};
        float *Features=nullptr, *B=nullptr, *D=nullptr;
        const size_t Elements=size_t(Frames)*Bands;
        if (!Ok(Api->CreateTensorWithDataAsOrtValue(Memory,Audio.data(),Audio.size()*sizeof(float),InShape,2,
                ONNX_TENSOR_ELEMENT_DATA_TYPE_FLOAT,&Values.V[0])) ||
            !Ok(Api->Run(Mel,nullptr,&In,Values.V,1,&Feature,1,Values.V+1)) ||
            !Data(Values.V[1],Elements,Features) ||
            !Ok(Api->CreateTensorWithDataAsOrtValue(Memory,Features,Elements*sizeof(float),MelShape,3,
                ONNX_TENSOR_ELEMENT_DATA_TYPE_FLOAT,&Values.V[2])) ||
            !Ok(Api->Run(Net,nullptr,&Feature,Values.V+2,1,Out,2,Values.V+3)) ||
            !Data(Values.V[3],Frames,B) || !Data(Values.V[4],Frames,D)) return false;
        for (int I=Start; I<End; ++I)
        {
            if (!std::isfinite(B[I]) || !std::isfinite(D[I])) return false;
            Beat[I-Start]=1.f/(1.f+std::exp(-B[I]));
            Bar[I-Start]=1.f/(1.f+std::exp(-D[I]));
        }
        return true;
    }
};

// A phase table keeps the PCM time origin exact and limits aliasing on
// 44.1/48/96 kHz sources. Retain the stronger channel for antiphase stereo.
struct Resampler
{
    static constexpr int Phases=256;
    int Radius;
    vector<float> Weights;
    explicit Resampler(int Rate)
    {
        const double Cut=std::min(1.,double(SampleRate)/Rate);
        Radius=int(std::ceil(6./Cut));
        Weights.resize((Phases+1)*2*Radius);
        const auto Sinc=[](double X)
        {
            const double A=X*3.141592653589793;
            return std::abs(A)<1.e-10 ? 1. : std::sin(A)/A;
        };
        for (int P=0; P<=Phases; ++P)
        {
            float* W=Weights.data()+P*2*Radius;
            double Sum=0.;
            for (int K=0; K<2*Radius; ++K)
            {
                const double X=K+1-Radius-double(P)/Phases;
                W[K]=float(Sinc(X*Cut)*Sinc(X/Radius));
                Sum+=W[K];
            }
            for (int K=0; K<2*Radius; ++K) W[K]/=float(Sum);
        }
    }
    void Fill(const std::int16_t* PCM,int Frames,int Rate,int Channels,int64_t First,vector<float>& Buffer) const
    {
        double L=0., R=0., LR=0.;
        const int Begin=std::max(0,int(First*Rate/SampleRate));
        const int End=std::min(Frames,int((First+int64_t(Buffer.size()))*Rate/SampleRate));
        if (Channels==2)
            for (int I=Begin; I<End; I+=17)
            {
                const double A=PCM[2*I], B=PCM[2*I+1];
                L+=A*A; R+=B*B; LR+=A*B;
            }
        const bool Mono=Channels==1 || LR<-.33*(L+R);
        const int Side=Mono && R>L ? 1 : 0;
        for (float& V : Buffer)
        {
            const int64_t Index=First++*Rate;
            if (Index<0) { V=0.f; continue; }
            const int A=int(Index/SampleRate)-Radius+1;
            const int Phase=int((Index%SampleRate*Phases+SampleRate/2)/SampleRate);
            const float* W=Weights.data()+Phase*2*Radius;
            float Sum=0.f;
            for (int J=std::max(0,-A); J<std::min(2*Radius,Frames-A); ++J)
            {
                const auto* S=PCM+(A+J)*Channels;
                Sum+=W[J]*float(Mono ? S[Side] : S[0]+S[1]);
            }
            V=Sum*(Mono ? 1.f/32768.f : 1.f/65536.f);
        }
    }
};
}

vector<JXMusicAnalysis::Prediction> Detect(const std::int16_t* PCM, std::size_t Frames, int Rate, int Channels,
    std::atomic<float>* Progress, const Paths& Files)
{
    if (!PCM || Rate<8000 || Rate>192000 || (Channels!=1 && Channels!=2) ||
        Frames>1073600000 || Frames<3*size_t(Rate)) return {};
    auto Report=[&](float Part)
    {
        if (!Progress) return true;
        float Prior=Progress->load();
        while (Prior>=0.f && !Progress->compare_exchange_weak(Prior,.14f+.84f*Part)) {}
        return Prior>=0.f;
    };
    Runtime Ort;
    if (!Report(0.f) || !Ort.Open(Files)) return {};
    const int N=int((int64_t(Frames)*FPS+Rate-1)/Rate);
    vector<float> Beats(N),Bars(N),Audio;
    Resampler Filter(Rate);
    for (int At=0; At<N; At+=Core)
    {
        if (!Report(float(At)/N)) return {};
        const int Use=std::min(Core,N-At), Length=Use+2*Context;
        Audio.resize((Length-1)*Hop);
        Filter.Fill(PCM,int(Frames),Rate,Channels,int64_t(At-Context)*Hop,Audio);
        if (!Ort.Run(Audio,Length,Context,Context+Use,Beats.data()+At,Bars.data()+At)) return {};
    }
    vector<JXMusicAnalysis::Prediction> Out;
    for (int I=0; I<N; ++I)
    {
        if (Beats[I]<.18f) continue;
        const int A=std::max(0,I-5), B=std::min(N,I+6);
        if (std::max_element(Beats.begin()+A,Beats.begin()+B)!=Beats.begin()+I) continue;
        double Sum=0., Center=0.;
        float Bar=0.f;
        for (int J=std::max(0,I-1); J<=std::min(N-1,I+1); ++J)
        {
            const double W=double(Beats[J])*Beats[J];
            Sum+=W; Center+=J*W;
            Bar=std::max(Bar,Bars[J]);
        }
        Out.push_back({Center/(Sum*FPS),Beats[I],Bar});
    }
    return Out;
}
}
#endif
