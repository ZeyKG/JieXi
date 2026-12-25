#include "JXMusicAnalysis.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>

namespace JXMusicAnalysis
{
namespace
{
constexpr double Pi = 3.14159265358979323846;
constexpr double MinPeriod = 60. / 225.;
constexpr double MaxPeriod = 60. / 45.;
constexpr double WindowRadius = 4.8;
constexpr double WindowStep = 1.;

float Unit(double Value) { return static_cast<float>(std::clamp(Value, 0., 1.)); }
double Square(double X) { return X * X; }

struct Meter
{
    std::atomic<float>* Target;
    float Limit;
};

bool Report(Meter M, float Fraction)
{
    auto* Progress=M.Target;
    Fraction*=M.Limit;
    if (!Progress) return true;
    float Old = Progress->load(std::memory_order_relaxed);
    while (Old >= 0.f)
    {
        if (Progress->compare_exchange_weak(Old, Fraction, std::memory_order_relaxed)) return true;
    }
    return false;
}

template<class T>
int Lower(const std::vector<T>& List, double Time)
{
    return static_cast<int>(std::lower_bound(List.begin(), List.end(), Time,
        [](const T& Item, double T0) { return Item.Time < T0; }) - List.begin());
}

// One complex FFT carries two real channels. Summing the powers of the paired
// bins preserves side-only attacks that would vanish in a mono downmix.
constexpr int Size = 512, Half = Size / 2, Bands = 36;
struct Complex
{
    float R, I;
    float Power() const { return R * R + I * I; }
};
using Spectrum = std::array<float,Bands>;

struct Frame
{
    float Flux, Low, Mid, High, Level, Attack, Kick;
};

class SpectralFlux
{
    std::array<Complex,Size> Ring{}, Work{};
    std::array<Complex,Half> Roots{};
    std::array<float,Size> Hann{};
    std::array<int,Size> Reverse{};
    std::array<int,Half+1> Band{};
    Spectrum Recent{}, Older{};
    int Cursor = 0;

public:
    explicit SpectralFlux(double Rate)
    {
        for (int I = 0; I < Size; ++I)
        {
            const double Angle = 2. * Pi * I / Size;
            if (I < Half) Roots[I] = {static_cast<float>(std::cos(Angle)), static_cast<float>(-std::sin(Angle))};
            Hann[I] = static_cast<float>((1. - std::cos(Angle)) / Size);
            Reverse[I] = (Reverse[I/2] >> 1) | ((I & 1) * Half);
        }
        // Small, approximately ERB-spaced bands suppress vibrato and retain
        // harmonic changes in arrangements with little or no percussion.
        for (int I = 1; I <= Half; ++I)
        {
            const double Hz = I * Rate / Size;
            Band[I] = std::min(Bands-1, static_cast<int>(9.6 * std::log1p(Hz / 230.)));
        }
    }

    void Push(Complex Sample)
    {
        Ring[Cursor] = Sample;
        Cursor = (Cursor + 1) & (Size-1);
    }

    Frame Measure()
    {
        for (int I = 0; I < Size; ++I)
        {
            const Complex S = Ring[(Cursor + I) & (Size-1)];
            Work[Reverse[I]] = {S.R * Hann[I], S.I * Hann[I]};
        }
        for (int Step = 1; Step < Size; Step *= 2)
        {
            for (int Begin = 0; Begin < Size; Begin += 2 * Step)
            {
                for (int J = 0; J < Step; ++J)
                {
                    const Complex A = Work[Begin+J], B = Work[Begin+J+Step], W = Roots[J * (Half/Step)];
                    const Complex V{B.R * W.R - B.I * W.I, B.I * W.R + B.R * W.I};
                    Work[Begin+J] = {A.R + V.R, A.I + V.I};
                    Work[Begin+J+Step] = {A.R - V.R, A.I - V.I};
                }
            }
        }
        Spectrum Power{};
        for (int I = 1; I < Half; ++I)
            Power[Band[I]] += Work[I].Power() + Work[Size-I].Power();
        float Low = 0.f, Mid = 0.f, High = 0.f, Level = 0.f;
        float Impulse = 0.f, Kick = 0.f;
        for (int I = 0; I < Bands; ++I)
        {
            Level += Power[I];
            const float Amp = std::sqrt(Power[I]);
            // A compressed positive difference over both 5 and 10 ms. The
            // absolute term keeps a faint hat from drowning out a kick.
            const float Past = .35f * Recent[I] + .65f * Older[I];
            const float Rise = std::max(0.f, Amp - Past);
            Impulse += Rise * Rise;
            if (I<5) Kick += Rise * Rise;
            const float Attack = Rise * (1.f / (.010f + .55f * Amp + Past) + 3.f);
            if (I < 5) Low += Attack;       // up to ~157 Hz
            else if (I < 18) Mid += Attack; // up to ~1.27 kHz
            else High += Attack;
            Older[I] = Recent[I];
            Recent[I] = Amp;
        }
        const float Broad = 1.32f * Low + .63f * Mid + .35f * High;
        const float Change = std::sqrt(Impulse) / (.0025f + std::sqrt(Level));
        return {Broad*(.7f+.3f*Change), Low, Mid, High, std::sqrt(Level), Change,
            std::sqrt(Kick) / (.0025f + std::sqrt(Impulse))};
    }
};

struct Audio
{
    const std::int16_t* PCM;
    int Frames, Rate, Channels;
    double Duration() const { return double(Frames) / Rate; }

    bool Audible(double Time) const
    {
        const int Frame = static_cast<int>(Time * Rate);
        const int First = std::max(0,Frame-Rate/40)*Channels;
        const int Last = std::min(Frames,Frame+Rate/40)*Channels;
        for (int J=First; J<Last; ++J)
            if (std::abs(PCM[J]) > 12) return true;
        return false;
    }

    // The spectral peak alone is window-biased. Revisit the *original* PCM
    // near that peak, comparing a fresh millisecond with the previous 6 ms.
    double Refine(double Guess, double* Evidence=nullptr) const
    {
        const int Block = std::max(1, (Rate + 500) / 1000);
        const int Begin = static_cast<int>(std::round(Guess * Rate)) - 21 * Block;
        double Power[40]{}, Edge[40]{};
        double High = 0., Low = 0.;
        for (int I = 0; I < 40; ++I)
        {
            const int A = std::max(0, Begin + I * Block) * Channels;
            const int B = std::min(Frames, Begin + (I+1) * Block) * Channels;
            for (int J = A; J < B; ++J)
            {
                const int Sample = PCM[J];
                Power[I] += std::abs(Sample);
                Edge[I] += std::abs(Sample - (J >= Channels ? PCM[J-Channels] : 0));
            }
            Low = std::max(Low, Power[I]);
            High = std::max(High, Edge[I]);
        }
        double Best = -1.;
        int At = 21;
        for (int I = 6; I < 38; ++I)
        {
            const auto Rise = [I](const double* Values, double Peak)
            {
                double Background = 0.;
                for (int J = I-6; J < I; ++J) Background += Values[J] / 6.;
                const double Next = .65 * Values[I] + .23 * Values[I+1] + .12 * Values[I+2];
                return (Next - Background) / (1. + .15 * Peak + Background + .50 * Next);
            };
            const double Score = (Rise(Power,Low) + .85 * Rise(Edge,High)) / (1. + Square((I-21.) / 12.));
            if (Score > Best) { Best = Score; At = I; }
        }
        if (Evidence) *Evidence=Best;
        // Walk to the audible edge of an isolated attack, including the
        // partial millisecond at the start. Never snap onto background hiss.
        int Start = std::clamp(Begin + (At-1) * Block, 0, Frames-1);
        const double Threshold = Low * .07 / (Block * Channels);
        if (Power[At-2] <= .05 * Low)
        {
            const int End = std::min(Frames-1, Start + 4 * Block);
            for (; Start < End; ++Start)
            {
                if (std::abs(PCM[Start*Channels]) > Threshold ||
                    (Channels==2 && std::abs(PCM[Start*Channels+1]) > Threshold)) break;
            }
        }
        else Start = std::clamp(Begin + At * Block, 0, Frames-1);
        return double(Start) / Rate;
    }
};

bool Extract(const Audio& Input, Result& Out, Meter Progress)
{
    auto& Peaks = Out.Onsets;
    // Decimate into a small rolling FFT buffer; never allocate a resampled song.
    const int Stride = std::max(1, (Input.Rate + 7000) / 14000);
    const double AnalysisRate = double(Input.Rate) / Stride;
    const int Advance = static_cast<int>(std::round(AnalysisRate / 200.));
    const double Hop = Advance / AnalysisRate;
    const int Count = (Input.Frames - 1) / (Stride * Advance) + 1;
    SpectralFlux FFT(AnalysisRate);
    std::vector<Frame> Frames;
    Frames.reserve(Count);
    int Read = 0;
    // Normalize only very quiet sources for detection. Keep the original
    // PCM untouched, and cap the gain so a digital noise floor stays quiet.
    int PeakSample = 0, Lowest = 32767, Highest = -32768;
    for (int J=0; J<Input.Frames*Input.Channels && PeakSample<2048; ++J)
    {
        if ((J&0xfffff)==0 && !Report(Progress,0.f)) return false;
        Lowest = std::min(Lowest,int(Input.PCM[J]));
        Highest = std::max(Highest,int(Input.PCM[J]));
        PeakSample = (Highest-Lowest)/2;
    }
    if (PeakSample < 24) return true;
    const float Gain=std::clamp(2048.f/static_cast<float>(PeakSample),1.f,32.f);
    const float Scale = Gain / (32768.f * Stride);
    for (int I = 0; I < Count; ++I)
    {
        if ((I & 127)==0 && !Report(Progress, Unit(.62 * I / Count))) return false;
        for (; Read < Half + I * Advance; ++Read)
        {
            const int End = std::min((Read+1)*Stride, Input.Frames);
            int Left = 0, Right = 0;
            for (int J = Read*Stride; J < End; ++J)
            {
                Left += Input.PCM[J * Input.Channels];
                if (Input.Channels==2) Right += Input.PCM[J * 2 + 1];
            }
            FFT.Push({static_cast<float>(Left)*Scale, static_cast<float>(Right)*Scale});
        }
        Frames.push_back(FFT.Measure());
        const auto Bin = static_cast<std::size_t>(I * Hop / Result::LevelStep);
        if (Bin == Out.Levels.size()) Out.Levels.push_back(0.f);
        Out.Levels[Bin] += Frames.back().Level * Frames.back().Level;
    }
    for (float& Level : Out.Levels)
        Level = static_cast<float>(std::sqrt(Level * Hop / Result::LevelStep));

    // Adaptive threshold, local contrast and short-term spectral decay.
    double Sum = 0., Sum2 = 0.;
    int Lo = 0, Hi = 0;
    for (int I = 0; I < Count; ++I)
    {
        if ((I & 1023)==0 && !Report(Progress, Unit(.62 + .08 * I / Count))) return false;
        while (Hi < Count && Hi <= I+70)
        {
            const double X = Frames[Hi++].Flux;
            Sum += X; Sum2 += X * X;
        }
        while (Lo < I-70)
        {
            const double X = Frames[Lo++].Flux;
            Sum -= X; Sum2 -= X * X;
        }
        const double Mean = Sum / (Hi-Lo);
        const double Sigma = std::sqrt(std::max(0., Sum2 / (Hi-Lo) - Mean * Mean));
        const Frame& F = Frames[I];
        if (F.Flux < std::max(.04, Mean * 1.25 + (F.Attack > .55f ? .76 : 1.26) * Sigma) &&
            !(F.Attack>.7f && F.Flux>.04f && F.Flux>2.*Mean)) continue;
        bool Peak = true;
        for (int J = std::max(0,I-8); J <= std::min(Count-1,I+8); ++J)
            if (F.Flux < Frames[J].Flux || (J < I && F.Flux == Frames[J].Flux)) { Peak = false; break; }
        if (!Peak) continue;
        const double Contrast = (F.Flux - Mean) / (.12 + Mean + Sigma);
        if (Contrast < .93 && F.Attack < .39f && F.Flux < 3.*Mean) continue;
        const double Full = Frames[std::min(Count-1,I+3)].Level;
        const double Tail = Frames[std::min(Count-1,I+13)].Level;
        const double Decay = Unit(1. - Tail / (.0001 + Full));
        const double Bass = F.Low * 1.32, Mid = F.Mid * .63, High = F.High * .35;
        const double Balance = std::min(Mid,High) + .25 * std::min(Bass,Mid);
        const double Broad = Bass+Mid+High;
        const double Percussive = Unit((.28 * Bass + 2.9 * Balance + .15 * High) / Broad + .64 * Decay + .26 * F.Attack);
        const double Strength = (.25 + .75 * F.Flux / (1.55 + F.Flux)) *
            (.37 + .63 * Contrast / (1. + Contrast)) * (.71 + .29 * Percussive) * (.61+.55*F.Attack);
        Event P;
        P.Time = Input.Refine((I + .70) * Hop);
        P.Strength = Unit(Strength);
        P.Bass = Unit(.8 * Bass / Broad + .64*F.Kick);
        P.Percussion = Unit(Percussive);
        P.Bright = Unit((High * 1.55 + .56 * Mid) / Broad);
        if (!Peaks.empty() && P.Time - Peaks.back().Time < .058)
        {
            if (Peaks.back().Strength < P.Strength) Peaks.back() = P;
        }
        else Peaks.push_back(P);
    }
    return true;
}

double Salience(const Event& P)
{
    return P.Strength * (.48 + .28 * P.Percussion + .22 * P.Bass + .19 * P.Bright);
}

void Normalize(std::vector<Event>& Peaks, double Duration, Result& Out)
{
    if (Peaks.empty()) return;
    std::vector<float> Values;
    Values.reserve(Peaks.size());
    for (const Event& P : Peaks) Values.push_back(P.Strength);
    const int Q = static_cast<int>(.90 * (Values.size()-1));
    std::nth_element(Values.begin(),Values.begin()+Q,Values.end());
    const double Reference = std::max(.28, double(Values[Q]));
    std::vector<float> Strengths;
    Strengths.reserve(Peaks.size());
    int LastSection = -1;
    for (Event& P : Peaks)
    {
        const double Begin = std::max(0., P.Time-2.5);
        const double End = std::min(Duration, P.Time+2.5);
        const int First = Lower(Peaks,Begin), Last = Lower(Peaks,End);
        double Total = 0., Loud = 0., Drums = 0.;
        for (int I = First; I < Last; ++I)
        {
            const double Weight = Peaks[I].Strength;
            Total += Weight;
            Loud += Weight * Weight;
            if (Peaks[I].Percussion >= .68f) Drums += Weight;
        }
        const double Local = Loud / std::max(.001, Total);
        Strengths.push_back(Unit(P.Strength / (.56 * Reference + .64 * Local)));
        const double DurationHere = std::max(1.,End-Begin);
        const double Events = (Last-First) / DurationHere;
        const double Power = Total / (Reference * DurationHere);
        P.Density = Unit(.062 * Events + .110 * Power);
        const int Section = static_cast<int>(P.Time / 6.);
        if (Drums > .42 * Total && Last-First >= 4 && LastSection != Section)
        {
            ++Out.DrumSections;
            LastSection = Section;
        }
    }
    for (std::size_t I=0; I<Peaks.size(); ++I) Peaks[I].Strength = Strengths[I];
}

struct Grid
{
    double Period = 0., Anchor = 0., Quality = 0.;
    double Score = 0.;
    int Parent = 0;
    double Nearest(double T) const { return Anchor + std::round((T-Anchor)/Period)*Period; }
};

struct Evidence { double Time, Weight, Relevance, Timbre; };

// Fit a period and phase jointly, using circular phase voting followed by
// weighted least squares on the unwrapped, pulse-aligned observations.
Grid Fit(const std::vector<Evidence>& Points, double Center, double Period,
    double Anchor=std::numeric_limits<double>::quiet_NaN())
{
    constexpr int Bins = 64;
    double Phase[Bins]{};
    double Total = 0.;
    for (const Evidence& P : Points)
    {
        const double Fraction = (P.Time-Center) / Period;
        const int Bin = static_cast<int>((Fraction - std::floor(Fraction))*Bins) % Bins;
        const double Vote = P.Weight * P.Weight * P.Relevance;
        Phase[Bin] += Vote;
        Total += Vote;
    }
    double Max = -1.;
    int Choice = 0;
    const int Reach = std::clamp(static_cast<int>(.052 * Bins / Period + .5), 2, 10);
    for (int I=0; I<Bins; ++I)
    {
        double Sum = Phase[I];
        for (int D=1; D<Reach; ++D)
            Sum += (1. - double(D)/Reach) * (Phase[(I+D)%Bins] + Phase[(I-D+Bins)%Bins]);
        if (Sum > Max) { Max = Sum; Choice = I; }
    }
    Grid G{Period, std::isfinite(Anchor) ? Anchor : Center + (Choice+.5)*Period/Bins};
    for (int Pass = 0; Pass < 3; ++Pass)
    {
        const double Radius = std::min(.17 * G.Period, .085 - .015 * Pass);
        double S = 0., X = 0., Y = 0., XY = 0., XX = 0.;
        for (const Evidence& P : Points)
        {
            const double Index = std::round((P.Time - G.Anchor) / G.Period);
            const double Delta = P.Time - G.Anchor - Index * G.Period;
            if (std::abs(Delta) >= Radius) continue;
            const double W = Square(P.Weight) * P.Relevance * Square(1. - Square(Delta / Radius));
            S += W; X += W*Index; Y += W*Delta; XY += W*Index*Delta; XX += W*Index*Index;
        }
        const double Det = S*XX - X*X;
        if (Det < 1.e-8) break;
        G.Anchor += (Y*XX - X*XY) / Det;
        G.Period = std::clamp(G.Period + (S*XY - X*Y) / Det, MinPeriod, MaxPeriod);
    }

    // Separate coverage (do most predicted beats sound?) from concentration
    // (do important notes land on this pulse?). Their trade-off rejects
    // double-time grids made of empty beats and half-time subharmonics alike.
    const double Radius = std::min(.068, G.Period * .15);
    double On = 0., Off = 0., Covered = 0., Expected = 0.;
    double EvenOdd[2]{}, Timbre[2]{}, Weight[2]{};
    double Best = 0., Last = -100.;
    int Matched = 0;
    for (const Evidence& P : Points)
    {
        const double Beat = G.Nearest(P.Time);
        const double Error = std::abs(P.Time - Beat);
        if (Error <= Radius)
        {
            const double Quality = 1. - .85 * Square(Error / Radius);
            On += Square(P.Weight) * Quality * P.Relevance;
            const int Parity = std::abs(static_cast<int>(std::round((Beat-G.Anchor)/G.Period))) % 2;
            EvenOdd[Parity] += P.Weight * P.Relevance;
            Timbre[Parity] += P.Timbre * P.Relevance;
            Weight[Parity] += P.Relevance;
            if (Beat > Last+.5*G.Period)
            {
                Covered += Best;
                Best = 0.;
                Last = Beat;
                ++Matched;
            }
            Best = std::max(Best, std::min(1.,P.Weight*1.25) * Quality * P.Relevance);
        }
        else if (.5*G.Period-Error < Radius)
            Off += Square(P.Weight) * P.Relevance * (1. - Square((.5 * G.Period - Error) / Radius));
    }
    Covered += Best;
    const double First = G.Anchor + G.Period * std::ceil((Points.front().Time - Radius - G.Anchor) / G.Period);
    for (double T = First; T < Points.back().Time + Radius; T += G.Period)
        Expected += std::max(.12, 1. - Square((T-Center)/WindowRadius));
    const double Cover = Unit(Covered / std::max(.01,Expected));
    const double Focus = Unit(On / std::max(.01,Total));
    const double HalfSupport = Unit(Off / std::max(.01,Total));
    const double TempoPrior = 1. / (1. + 3.8 * Square(std::log(G.Period / .526)));
    // A fast, uniformly accented metronome is a legitimate fast pulse. A
    // similarly fast pattern with alternating dynamics/timbres and an
    // additional layer of subdivisions is often the eighth-note layer.
    double Color = 0., Contrast = 0.;
    if (Weight[0] > 1. && Weight[1] > 1.)
    {
        Contrast = std::abs(EvenOdd[0]/Weight[0] - EvenOdd[1]/Weight[1]);
        Color = std::abs(Timbre[0]/Weight[0] - Timbre[1]/Weight[1]);
    }
    const double Fast = Unit((.412-G.Period)/.105) * Unit(1.25*Color + 2.5*Contrast + 2.6*HalfSupport);
    const double Pattern = Unit((Color-.34)/.34)*Unit((Contrast-.06)/.09)*Unit((.69-G.Period)/.09);
    const double Metric = std::max(.96*Pattern, Fast);
    G.Quality = (.45 * Cover + .43 * Focus + .17 * HalfSupport + .12 * TempoPrior - .165 * Metric) *
        Unit((Matched-1) * .36);
    return G;
}

// The inter-onset interval histogram proposes local tempi. Vote at several
// integer subdivisions of each interval so missing beats need not be filled
// before tempo estimation. Each window keeps competing hypotheses.
std::vector<Grid> Hypotheses(const std::vector<Event>& Peaks, double Center)
{
    std::vector<Evidence> Points;
    for (int I = Lower(Peaks,Center-WindowRadius), End = Lower(Peaks,Center+WindowRadius); I<End; ++I)
    {
        const Event& E = Peaks[I];
        Points.push_back({E.Time,Salience(E),std::max(.12,1.-Square((E.Time-Center)/WindowRadius)),E.Bass-E.Bright});
    }
    if (Points.size() < 3) return {};
    constexpr int Scale = 250;
    constexpr int MinBin = static_cast<int>(MinPeriod * Scale), MaxBin = static_cast<int>(MaxPeriod * Scale + .5);
    double Hist[MaxBin+6]{};
    for (std::size_t I = 0; I<Points.size(); ++I)
    {
        for (std::size_t J = I+1; J<Points.size(); ++J)
        {
            const double Delta = Points[J].Time-Points[I].Time;
            if (Delta > 4.4) break;
            if (Delta < MinPeriod - .04) continue;
            const double Weight = Points[I].Weight * Points[J].Weight * Points[I].Relevance * Points[J].Relevance;
            for (int Div = 1; Div <= 10; ++Div)
            {
                const double Bin = Delta * Scale / Div;
                if (Bin < MinBin-3) break;
                if (Bin > MaxBin+3) continue;
                const int N = static_cast<int>(Bin);
                const double W = Weight / (.75 + .25 * Div);
                Hist[N] += (N+1.-Bin) * W;
                Hist[N+1] += (Bin-N) * W;
            }
        }
    }
    double Smooth[MaxBin+1]{};
    for (int B = MinBin; B <= MaxBin; ++B)
        for (int J=-4; J<=4; ++J) Smooth[B] += Hist[B+J] * (5-std::abs(J));
    std::vector<Grid> Fits;
    for (int Rank = 0; Rank < 13; ++Rank)
    {
        const int B = static_cast<int>(std::max_element(Smooth+MinBin, Smooth+MaxBin+1) - Smooth);
        if (Smooth[B] <= 0.) break;
        const double Period = std::clamp(double(B)/Scale,MinPeriod,MaxPeriod);
        const Grid Choice = Fit(Points, Center, Period);
        if (Choice.Quality > .08) Fits.push_back(Choice);
        const int Width = std::max(3, static_cast<int>(.023*B));
        for (int J = std::max(MinBin,B-Width); J <= std::min(MaxBin,B+Width); ++J) Smooth[J] = 0.;
    }
    std::sort(Fits.begin(),Fits.end(),[](const Grid& A, const Grid& B){return A.Quality > B.Quality;});
    if (Fits.size()>8) Fits.resize(8);
    return Fits;
}

double Transition(const Grid& A,const Grid& B,double Time)
{
    const double Speed = std::abs(std::log(A.Period / B.Period));
    const double Phase = std::abs(B.Nearest(A.Nearest(Time)) - A.Nearest(Time));
    // Capped cost allows genuine abrupt changes while smoothing octave flips.
    return std::min(.38, 2.4*Speed + .22 * std::min(1.,Square(Phase/.105)));
}

// A sustained backing track may temporarily lose its main accent under a
// fill or syncopated bass. Refit a long-term lattice only when both tempo and
// phase agree across most windows. Local transients must still support it.
void Stabilize(Result& Out, double Duration, std::vector<Grid>& Track)
{
    if (Out.BPM<=0. || Duration<12.) return;
    const double Period=60./Out.BPM;
    int SameTempo=0, Active=0;
    for (const Grid& G : Track)
    {
        if (G.Quality<=0.) continue;
        ++Active;
        if (std::abs(G.Period/Period-1.)<.015) ++SameTempo;
    }
    if (SameTempo<.62*Active) return;
    std::vector<Evidence> Votes;
    Votes.reserve(Track.size());
    for (int I=0; I<static_cast<int>(Track.size()); ++I)
    {
        const Grid& G=Track[I];
        if (std::abs(G.Period/Period-1.)<.015)
            Votes.push_back({G.Nearest((I+.5)*WindowStep),G.Quality,1.,0.});
    }
    if (Votes.size()<6) return;
    const Grid Consensus=Fit(Votes,.5*Duration,Period);
    const auto Aligned = [&Consensus](const Evidence& P)
    {
        return std::abs(P.Time-Consensus.Nearest(P.Time))<.054;
    };
    if (std::count_if(Votes.begin(),Votes.end(),Aligned)<.56*Active) return;
    Out.BPM=60./Consensus.Period;
    for (int I=0; I<static_cast<int>(Track.size()); ++I)
    {
        Grid& G=Track[I];
        const double Center=(I+.5)*WindowStep;
        if (!G.Period) continue;
        const double Nearest=Consensus.Nearest(Center);
        if (std::abs(G.Period/Period-1.)>.035 && G.Quality>.63) continue;
        std::vector<Evidence> Points;
        for (int J=Lower(Out.Onsets,Center-WindowRadius), End=Lower(Out.Onsets,Center+WindowRadius); J<End; ++J)
        {
            const Event& E=Out.Onsets[J];
            Points.push_back({E.Time,Salience(E),std::max(.12,1.-Square((E.Time-Center)/WindowRadius)),E.Bass-E.Bright});
        }
        if (Points.size()<3) continue;
        const Grid AlignedGrid=Fit(Points,Center,Consensus.Period,Nearest);
        if (AlignedGrid.Quality >= .38 && AlignedGrid.Quality >= .76*G.Quality)
            G=AlignedGrid;
    }
}

bool TrackTempo(Result& Out,double Duration,std::vector<Grid>& Track,Meter Progress)
{
    const int Count = static_cast<int>(std::ceil(Duration / WindowStep));
    std::vector<std::vector<Grid>> Choices(Count);
    Track.resize(Count);
    for (int I=0; I<Count; ++I)
    {
        if ((I & 7)==0 && !Report(Progress, Unit(.70 + .22 * I / Count))) return false;
        auto& Here = Choices[I];
        Here = Hypotheses(Out.Onsets, (I+.5) * WindowStep);
        for (Grid& G : Here)
        {
            G.Score = G.Quality;
            if (!I || Choices[I-1].empty()) continue;
            double Best = -1.e9;
            int Index = 0;
            for (const Grid& Prev : Choices[I-1])
            {
                const double Trial = Prev.Score - Transition(Prev,G,I*WindowStep);
                if (Trial > Best) { Best = Trial; G.Parent = Index; }
                ++Index;
            }
            G.Score += Best;
        }
    }
    // Backtrace each contiguous active region. No arbitrary phase reset
    // every few seconds; an unmetered rest can separate unrelated tempi.
    int Parent = -1;
    double Quality = 0., Weighted = 0.;
    double Modes[226]{};
    for (int I=Count-1; I>=0; --I)
    {
        if (Choices[I].empty()) { Parent = -1; continue; }
        if (Parent < 0)
        {
            Parent = 0;
            for (int J=1; J<static_cast<int>(Choices[I].size()); ++J)
                if (Choices[I][J].Score > Choices[I][Parent].Score) Parent = J;
        }
        Grid& G = Track[I];
        G = Choices[I][Parent];
        Parent = G.Parent;
        const double BPM = 60. / G.Period;
        for (int B = std::max(45,int(BPM)-4); B<=std::min(225,int(BPM)+4); ++B)
            Modes[B] += Square(G.Quality) / (1. + Square((B-BPM)/1.6));
        Quality += Square(G.Quality);
        Weighted += G.Quality;
    }
    if (Weighted <= 0.) return true;
    Out.Confidence = Unit((Quality/Weighted - .23)/.71);
    const double Mode = double(std::max_element(Modes+45,Modes+226) - Modes);
    double Sum = 0., Weight = 0.;
    for (const Grid& G : Track)
    {
        if (!G.Period) continue;
        const double BPM = 60. / G.Period;
        if (std::abs(BPM-Mode) > 2.5) continue;
        const double W = Square(G.Quality);
        Sum += W * BPM;
        Weight += W;
    }
    if (Weight > 0. && Out.Confidence >= .22f)
    {
        Out.BPM = Sum / Weight;
        if (Weight < .22 * Quality)
        {
            // Continuous accelerando: no narrow tempo mode explains a
            // substantial part of the song. Report its time median.
            std::vector<double> Tempi;
            for (const Grid& G : Track)
                if (G.Quality>.36) Tempi.push_back(60./G.Period);
            if (!Tempi.empty())
            {
                const auto Mid=Tempi.begin()+Tempi.size()/2;
                std::nth_element(Tempi.begin(),Mid,Tempi.end());
                Out.BPM=*Mid;
            }
        }
    }
    return true;
}

// A strong second transient can mask the initial drum hit in a dense mix.
// Only revisit a late peak if the surrounding pulses agree. The replacement
// must be a distinct PCM attack, never just the predicted grid position.
void RecoverEarlyAttacks(const Audio& Input, std::vector<Event>& Peaks, const std::vector<Grid>& Track)
{
    // Defer changes so one correction cannot vote for the next.
    struct Correction { int Index; double Time; };
    std::vector<Correction> Changes;
    for (int I=1; I+1<int(Peaks.size()); ++I)
    {
        const double T=Peaks[I].Time;
        const auto& G=Track[std::min(int(T/WindowStep),int(Track.size())-1)];
        if (G.Quality<.45 || G.Period<=0.) continue;
        // Compare with the same phase of nearby beats, including offbeats.
        double Residuals[8];
        int Count=0;
        for (int Step=-4; Step<=4; ++Step)
        {
            if (!Step) continue;
            const double Target=T+Step*G.Period;
            const int J=Lower(Peaks,Target-.040);
            if (J<int(Peaks.size()) && Peaks[J].Time<=Target+.040 && Peaks[J].Strength>=.20f)
                Residuals[Count++]=Peaks[J].Time-Target;
        }
        if (Count<4) continue;
        std::sort(Residuals,Residuals+Count);
        const double Delta=.5*(Residuals[Count/2]+Residuals[(Count-1)/2]);
        if (Delta>-.006 || Delta<-.034) continue;
        const int Support=int(std::count_if(Residuals,Residuals+Count,[Delta](double R){return std::abs(R-Delta)<.006;}));
        if (Support<3 || 2*Support<Count) continue;
        double Early=0.,Current=0.;
        const double At=Input.Refine(T+Delta,&Early);
        if (std::abs(At-T-Delta)>.005 || T-At<.005 || T-At>.035 ||
            At-Peaks[I-1].Time<.058 || Early<.24) continue;
        Input.Refine(T,&Current);
        if (Early>=.80*Current) Changes.push_back({I,At});
    }
    for (const auto& C : Changes) Peaks[C.Index].Time=C.Time;
}

struct Candidate
{
    double Time;
    int Peak;
    double Period = 0., Phase = 0., Confidence = 0.;
    double Score = 0.;
    int Parent = -1;
};

// Build a pulse path over measured attacks and inexpensive bridge points.
// Phase votes never alter the measured PCM timestamps of matched attacks.
bool Trace(const Audio& Input, Result& Out, const std::vector<Grid>& Track, Meter Progress)
{
    std::vector<Event>& Peaks = Out.Onsets;
    std::vector<Candidate> Steps;
    Steps.reserve(2*Peaks.size());
    const int N = static_cast<int>(Peaks.size());
    for (int I=0; I<N; ++I) Steps.push_back({Peaks[I].Time,I});
    const int Count = static_cast<int>(Track.size());
    for (int I=0; I<Count; ++I)
    {
        const Grid& G=Track[I];
        if (G.Quality < .38) continue;
        const double Begin=I*WindowStep;
        const double Start=G.Anchor + G.Period*std::ceil((Begin-G.Anchor)/G.Period);
        for (double T=Start; T<Begin+WindowStep; T+=G.Period)
        {
            const int At=Lower(Peaks,T);
            if (At==0 || At==N || Peaks[At].Time-Peaks[At-1].Time > std::min(2.1,2.15*G.Period)) continue;
            const double Near=std::min(Peaks[At].Time-T,T-Peaks[At-1].Time);
            if (Near > std::min(.085,.18*G.Period) && Input.Audible(T)) Steps.push_back({T,-1});
        }
    }
    std::sort(Steps.begin(), Steps.end(), [](const Candidate& A,const Candidate& B){return A.Time<B.Time;});
    const int M = static_cast<int>(Steps.size());
    int Best = -1;
    for (int I=0; I<M; ++I)
    {
        if ((I & 255)==0 && !Report(Progress, Unit(.92 + .07 * I / M))) return false;
        Candidate& P=Steps[I];
        const int Index = std::clamp(static_cast<int>(P.Time/WindowStep),0,Count-1);
        const Grid& G=Track[Index];
        if (G.Period <= 0.) continue;
        P.Period=G.Period;
        double Weight = 0.;
        for (int J=std::max(0,Index-2); J<=std::min(Count-1,Index+2); ++J)
        {
            const Grid& Other = Track[J];
            if (!Other.Period || std::abs(Other.Period-P.Period) > .075 * P.Period) continue;
            const double W=1. / (1. + Square((J+.5) * WindowStep - P.Time));
            const double Error=(Other.Nearest(P.Time)-P.Time) / std::min(.056,.15*Other.Period);
            P.Phase += W / (1. + Error*Error);
            P.Confidence += W * Other.Quality;
            Weight += W;
        }
        P.Phase /= Weight;
        P.Confidence = Unit((P.Confidence/Weight-.21)/.65);
        const double Accent = P.Peak<0 ? 0. : Salience(Peaks[P.Peak]);
        const double Support = P.Phase*(.38+.4*P.Confidence);
        const double Local = Support + .73*Accent - (P.Peak<0 ? .40 : .27);
        if (P.Peak>=0)
        {
            Peaks[P.Peak].Period=P.Period;
            Peaks[P.Peak].Confidence=Unit(.48*P.Confidence+.25*Accent+.24*P.Phase);
        }

        // Favor a regular chain while allowing accelerandi, rubato, pickup
        // beats and deliberate tempo jumps at section boundaries.
        P.Score = 0.;
        if (Best >= 0 && Steps[Best].Score > 1.06 &&
            P.Time-Steps[Best].Time >= .60*std::min(P.Period,Steps[Best].Period))
        {
            P.Score = Steps[Best].Score - 1.06;
            P.Parent = Best;
        }
        for (int J=I-1; J>=0; --J)
        {
            const Candidate& Prev=Steps[J];
            const double Gap=P.Time-Prev.Time;
            if (Gap > MaxPeriod * 1.55) break;
            if (Prev.Period==0. || Gap < .60 * std::min(Prev.Period,P.Period)) continue;
            double Error=std::min(std::abs(Gap/Prev.Period-1.),std::abs(Gap/P.Period-1.));
            // An abrupt tempo change can begin inside a one-second cell.
            // Also allow the next fitted period at a supported boundary.
            if (P.Peak>=0 && Prev.Peak>=0 && Index+1<Count && Track[Index+1].Period>0.)
                Error=std::min(Error,std::abs(Gap/Track[Index+1].Period-1.)+.035);
            const double Trial=Prev.Score - std::min(1.05, 3.6 * std::max(0.,Error-.025));
            if (Trial > P.Score) { P.Score = Trial; P.Parent = J; }
        }
        P.Score += Local;
        if (Best < 0 || P.Score > Steps[Best].Score) Best = I;
    }

    for (int I=Best; I>=0; I=Steps[I].Parent)
    {
        const Candidate& Step = Steps[I];
        Event Beat;
        if (Step.Peak>=0)
        {
            Event& Peak=Peaks[Step.Peak];
            if (Step.Phase < .10 && Step.Confidence < .14) continue;
            Peak.IsBeat=true;
            Beat=Peak;
            Beat.Confidence=Unit(.43*Step.Confidence+.34*Step.Phase+.23*Beat.Strength);
        }
        else
        {
            // Keep model-only beats weak; do not mistake them for transients.
            if (Step.Phase < .4) continue;
            Beat.Time=Step.Time;
            Beat.Period=Step.Period;
            Beat.Strength=Unit(.19*Step.Confidence);
            Beat.Confidence=Unit(.44*Step.Confidence*Step.Phase);
            Beat.Density=Peaks[Lower(Peaks,Step.Time)].Density;
        }
        Beat.IsBeat=true;
        Out.Beats.push_back(Beat);
    }
    std::reverse(Out.Beats.begin(),Out.Beats.end());
    return true;
}

void Subdivide(Result& Out)
{
    Out.Subdivisions.clear();
    for (const Event& O : Out.Onsets)
    {
        if (O.IsBeat || O.Strength<.31f) continue;
        const int J = Lower(Out.Beats,O.Time);
        if (!J || J>=static_cast<int>(Out.Beats.size())) continue;
        const Event& A=Out.Beats[J-1];
        const Event& B=Out.Beats[J];
        const double Gap=B.Time-A.Time;
        if (Gap<MinPeriod*.75 || Gap>std::max(A.Period,B.Period)*1.28) continue;
        const double Fraction=(O.Time-A.Time)/Gap;
        const double Dist=std::abs(Fraction-.5);
        // Off-beat eighths, swing/triplets, and sufficiently accented sixteenths.
        double Error=std::min(Dist, std::abs(Dist-1./6.));
        if (O.Strength>.53f) Error=std::min(Error,std::abs(Dist-.25));
        const double Tolerance=std::min(.052/Gap,.09);
        if (Error > Tolerance) continue;
        Event Sub=O;
        Sub.Period=Gap;
        Sub.Confidence=Unit((.4*O.Strength + .3*(A.Confidence+B.Confidence)) * (1.-.4*Error/Tolerance));
        Out.Subdivisions.push_back(Sub);
    }
}

void MarkBars(Result& Out)
{
    // DSP-only mode still recognizes repeating accent patterns. Only use
    // this as weak evidence, and compare ternary and four-beat groupings.
    auto& Beats=Out.Beats;
    for (int I=0; I<int(Beats.size()); ++I)
    {
        Event& B=Beats[I];
        if (B.Downbeat>0.f || !B.Period) continue;
        for (int Cycle : {3,4})
        {
            double Aligned=0.,Other=0.;
            int Count=0,Rest=0;
            for (int J=std::max(0,I-2*Cycle); J<=std::min(int(Beats.size())-1,I+2*Cycle); ++J)
            {
                const auto& P=Beats[J];
                if (std::abs(P.Time-B.Time-(J-I)*B.Period)>.18*B.Period) continue;
                const double Accent=Salience(P)*(.75+.35*P.Bass);
                if ((J-I)%Cycle==0) { Aligned+=Accent; ++Count; }
                else { Other+=Accent; ++Rest; }
            }
            if (Count>=3 && Rest>=5)
                B.Downbeat=std::max(B.Downbeat,.55f*Unit((Aligned/Count-Other/Rest-.035)*3.5));
        }
    }
}
}

// The model sees musical context at 50 Hz, the detector sees sample-level
// attacks. Estimate the relative lag anew in each neighborhood. This avoids
// pushing a whole song late because of a soft pickup or a laid-back snare.
void Fuse(Result& Out, const std::vector<Prediction>& Predictions)
{
    if (Predictions.size()<5 || Out.Onsets.size()<4) return;
    std::vector<Prediction> Pulse;
    for (const Prediction& P : Predictions)
    {
        if (!(P.Strength>=.36f) || !std::isfinite(P.Time) || P.Time<0.) continue;
        if (!Pulse.empty() && P.Time-Pulse.back().Time<.235)
        {
            if (P.Strength>Pulse.back().Strength) Pulse.back()=P;
        }
        else Pulse.push_back(P);
    }
    const int N=int(Pulse.size());
    if (N<5) return;
    auto nearest=[&](double T, double Radius)
    {
        int Best=-1;
        double Score=0.;
        for (int J=Lower(Out.Onsets,T-Radius); J<int(Out.Onsets.size()) && Out.Onsets[J].Time<=T+Radius; ++J)
        {
            const Event& P=Out.Onsets[J];
            const double Fit=(.18+Salience(P))/(1.+2.5*Square((T-P.Time)/Radius));
            if (Fit>Score) { Score=Fit; Best=J; }
        }
        return Best;
    };

    std::vector<Event> Confirmed;
    for (int I=0; I<N; ++I)
    {
        const Prediction& P=Pulse[I];
        const int A=std::max(0,I-4), Z=std::min(N-1,I+4);
        double Periods[8]{}, Offsets[9]{};
        int Valid=0, Matches=0;
        for (int J=A; J<=Z; ++J)
        {
            if (J>A)
            {
                const double Dt=Pulse[J].Time-Pulse[J-1].Time;
                if (Dt>=MinPeriod-.02 && Dt<=MaxPeriod+.02) Periods[Valid++]=Dt;
            }
            const int K=nearest(Pulse[J].Time-.009,.064);
            if (K>=0 && Out.Onsets[K].Strength>=.23f)
                Offsets[Matches++]=Out.Onsets[K].Time-Pulse[J].Time;
        }
        if (Valid<3 || Matches<3) continue;
        std::sort(Periods,Periods+Valid);
        const double Period=std::clamp(Periods[Valid/2],MinPeriod,MaxPeriod);
        int Agree=0;
        for (int J=0; J<Valid; ++J) Agree+=std::abs(Periods[J]/Period-1.)<.115;
        if (Agree<.58*(Z-A)) continue;
        auto Follows=[&](int J)
        {
            return J>=0 && J<N && std::abs(std::abs(P.Time-Pulse[J].Time)/Period-1.)<.14;
        };
        if (!Follows(I-1) && !Follows(I+1)) continue;
        std::sort(Offsets,Offsets+Matches);
        const double Lag=std::clamp(Offsets[Matches/2],-.045,.028);
        const double T=P.Time+Lag;
        const int K=nearest(T,std::min(.06,.14*Period));
        if (K<0) continue; // Never turn a prediction in a rest into a cue.
        Event E=Out.Onsets[K];
        const double Trust=P.Strength*(.5+.5*Agree/(Z-A))*(.62+.38*std::min(1.,Matches/5.));
        if (Trust<.4 || E.Strength<.13f) continue;
        if (!Confirmed.empty() && E.Time-Confirmed.back().Time<.65*Period) continue;
        E.IsBeat=true;
        E.Pulse=Unit(Trust);
        E.Downbeat=Unit(P.Downbeat*Trust);
        E.Period=Period;
        E.Confidence=Unit(.52*Trust+.27*E.Confidence+.21*E.Strength);
        Confirmed.push_back(E);
    }
    if (Confirmed.size()<4) return;

    // Suppress competing off-phase clocks only between agreeing detections.
    // At gaps, tempo changes and uncertain sections keep the DSP path.
    std::vector<Event> Merged;
    Merged.reserve(Out.Beats.size()+Confirmed.size());
    for (const Event& B : Out.Beats)
    {
        const int J=Lower(Confirmed,B.Time);
        const Event* Left=J>0 ? &Confirmed[J-1] : nullptr;
        const Event* Right=J<int(Confirmed.size()) ? &Confirmed[J] : nullptr;
        if ((Left && B.Time-Left->Time<.57*Left->Period) ||
            (Right && Right->Time-B.Time<.57*Right->Period)) continue;
        if (Left && Right && Right->Time-Left->Time<1.24*Left->Period) continue;
        Merged.push_back(B);
    }
    Merged.insert(Merged.end(),Confirmed.begin(),Confirmed.end());
    std::sort(Merged.begin(),Merged.end(),[](const Event& A,const Event& B){return A.Time<B.Time;});
    for (Event& P : Out.Onsets) P.IsBeat=false;
    for (const Event& B : Merged)
    {
        const int J=Lower(Out.Onsets,B.Time);
        if (J<int(Out.Onsets.size()) && Out.Onsets[J].Time==B.Time)
            Out.Onsets[J].IsBeat=true;
    }
    // Keep the precise long-span estimate when both clocks agree. Resolve
    // octave errors only if the neural pulse has sustained independent support.
    std::vector<double> Periods;
    for (int I=4; I<int(Confirmed.size()); ++I)
    {
        const Event& B=Confirmed[I];
        const double Step=(B.Time-Confirmed[I-4].Time)/4.;
        if (B.Pulse>.67 && std::abs(Step/B.Period-1.)<.05) Periods.push_back(Step);
    }
    if (Periods.size()>=8 && Periods.size()>.52*Merged.size())
    {
        std::sort(Periods.begin(),Periods.end());
        const double Median=Periods[Periods.size()/2];
        const double Ratio=Out.BPM*Median/60.;
        if (Periods[Periods.size()*3/4]-Periods[Periods.size()/4]<.055*Median &&
            (!Out.BPM || Out.Confidence<.36 || std::abs(Ratio-2.)<.08 || std::abs(Ratio-.5)<.02))
        {
            double Total=0.; int Count=0;
            for (double Dt : Periods)
                if (std::abs(Dt-Median)<.02*Median) { Total+=Dt; ++Count; }
            Out.BPM=std::clamp(60.*Count/Total,45.,225.);
        }
    }
    Out.Confidence=std::max(Out.Confidence,Unit(.85*Confirmed.size()/Merged.size()));
    Out.Beats.swap(Merged);
    MarkBars(Out);
    Subdivide(Out);
}

Result Analyze(const std::int16_t* PCM, std::size_t Frames, int Rate, int Channels, std::atomic<float>* Target, float ProgressLimit)
{
    const Meter Progress{Target,ProgressLimit};
    Result Out;
    if (!Report(Progress,0.f)) return {};
    if (PCM && Frames>=1 && Frames<=std::size_t(std::numeric_limits<int>::max()/2-65536) &&
        Rate>=8000 && Rate<=192000 && (Channels==1 || Channels==2))
    {
        const Audio Input{PCM,static_cast<int>(Frames),Rate,Channels};
        if (!Extract(Input,Out,Progress)) return {};
        Normalize(Out.Onsets,Input.Duration(),Out);
        if (Out.Onsets.size()>=3)
        {
            std::vector<Grid> Track;
            if (!TrackTempo(Out,Input.Duration(),Track,Progress)) return {};
            Stabilize(Out,Input.Duration(),Track);
            RecoverEarlyAttacks(Input,Out.Onsets,Track);
            if (!Trace(Input,Out,Track,Progress)) return {};
            MarkBars(Out);
            Subdivide(Out);
        }
    }
    if (!Report(Progress,1.f)) return {};
    return Out;
}
}
