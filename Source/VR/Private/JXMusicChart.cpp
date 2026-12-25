#include "JXMusicChart.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>

namespace JXMusicChart
{
namespace
{
using JXMusicAnalysis::Event;
using std::vector;

double Smooth(double x)
{
    x = std::clamp(x, 0., 1.);
    return x*x*(3.-2.*x);
}

std::uint32_t Mix(std::uint32_t x)
{
    x ^= x >> 16; x *= 0x7feb352du;
    x ^= x >> 15; x *= 0x846ca68bu;
    return x ^ (x >> 16);
}

struct Candidate
{
    Event Hit;
    double Accent, TargetGap, Phase;
    int Burst=0, BurstIndex=0;
};

vector<Candidate> Candidates(const JXMusicAnalysis::Result& music, const Limits& window)
{
    vector<Candidate> events;
    if (music.Beats.empty() && music.Onsets.size()<4) return events;
    auto add = [&](const vector<Event>& source, double bias)
    {
        for (Event hit : source)
        {
            hit.Time += window.Shift;
            if (hit.Time < window.Start || hit.Time > window.End || !std::isfinite(hit.Time)) continue;
            // An interpolated beat needs support. Never play a synthetic metronome across a rest.
            if (hit.Confidence < .04f && hit.Strength < .14f) continue;
            const double accent = .48*hit.Strength + .24*hit.Confidence +
                .18*hit.Percussion + .10*hit.Bass + bias + .10*hit.Pulse + .14*hit.Downbeat + .51*hit.Vocal;
            events.push_back({hit,accent,0.,0.});
        }
    };
    add(music.Beats,.22);
    add(music.Subdivisions,-.12);
    // Recover accents in unmetered passages, without pulling stable sections off the beat.
    const bool freeTime = music.Beats.empty() || music.BPM <= 0.;
    for (Event hit : music.Onsets)
    {
        if (!freeTime && hit.Strength < .28f) continue;
        auto it = std::lower_bound(music.Beats.begin(),music.Beats.end(),hit.Time-.52,
            [](const Event& a, double b){return a.Time < b;});
        if (!freeTime && it != music.Beats.end() && it->Time < hit.Time+.52) continue;
        hit.Time += window.Shift;
        if (hit.Time >= window.Start && hit.Time <= window.End && hit.Strength >= .16f)
            events.push_back({hit,.62*hit.Strength+.21*hit.Percussion,0.,0.});
    }
    std::sort(events.begin(),events.end(),[](const Candidate& a,const Candidate& b){return a.Hit.Time<b.Hit.Time;});
    vector<Candidate> peaks;
    for (const auto& e : events)
    {
        if (!peaks.empty() && e.Hit.Time - peaks.back().Hit.Time < .09)
        {
            if (e.Accent > peaks.back().Accent) peaks.back() = e;
        }
        else peaks.push_back(e);
    }
    return peaks;
}

// Score the quiet passage immediately BEFORE an audible re-entry. Using the
// normalized onset strength alone would mistake a soft repeated riff for a drop.
int FirstGuard(const JXMusicAnalysis::Result& music, const Limits& w,
    const vector<Candidate>& peaks, double pause, double recovery)
{
    const double first = peaks.front().Hit.Time, last = peaks.back().Hit.Time;
    const double span = last-first;
    const double center = std::clamp(.5*(last+w.Shift) + .5*pause,
        first+pause+.28*std::max(0.,span-pause-recovery), first+span-recovery);
    auto activity = [&](double from, double to)
    {
        from -= w.Shift;
        to -= w.Shift;
        double energy = 0.;
        if (!music.Levels.empty())
        {
            constexpr double step = JXMusicAnalysis::Result::LevelStep;
            const int lo = std::max(0,int(std::round(from/step)));
            const int hi = std::min(int(music.Levels.size()), int(std::round(to/step)));
            for (int i=lo; i<hi; ++i) energy+=music.Levels[i];
            return energy/std::max(1,hi-lo);
        }
        // Standalone charts without a level envelope can still detect rests.
        auto it=std::lower_bound(peaks.begin(),peaks.end(),from+w.Shift,
            [](const Candidate& a, double time){ return a.Hit.Time<time; });
        for (;it!=peaks.end() && it->Hit.Time<to+w.Shift; ++it) energy+=it->Hit.Strength;
        return energy/(to-from);
    };
    int chosen = -1;
    double best = -std::numeric_limits<double>::infinity();
    for (int i=1; i<int(peaks.size())-1; ++i)
    {
        const Candidate& c = peaks[i];
        const double t = c.Hit.Time;
        if (t-first < pause || last-t < recovery) continue;
        // A supported off-beat is preferable to a synthetic clock tick,
        // especially where a tempo change interrupts the pulse tracker.
        if (music.GuardAnchor>=0. && std::abs(t-w.Shift-music.GuardAnchor)<.00001) return i;
        if (c.Hit.Strength < .14f) continue;
        const double during = activity(t-pause+.15,t-.08);
        const double recent = activity(t-1.5,t-.08);
        const double after = activity(t,t+2.);
        const double contrast = (after-during)/(after+during+1.e-8);
        const double returnHit = (after-recent)/(after+recent+1.e-8);
        const double location = (t-center)/std::max(6.,.20*span);
        const double outer = std::max(0.,std::abs(location)-1.);
        const double score = 1.5*c.Accent + .28*c.Hit.Bass + .18*c.Hit.Percussion +
            2.8*contrast + 1.45*returnHit - .78*location*location - 4.*outer*outer;
        if (score>best) {best=score; chosen=i;}
    }
    return chosen;
}

// Preserve the original attack/guard progression over the boss part only.
void BossPacing(vector<Candidate>& peaks, const Limits& window)
{
    const double start = peaks.front().Hit.Time;
    const double span = std::max(1.,peaks.back().Hit.Time-start);
    for (auto& e : peaks)
    {
        const double p = (e.Hit.Time-start)/span;
        const double ramp = Smooth(p/.62);
        const double tail = Smooth((p-.84)/.15);
        // The fixed charts average ~52 actions/min in the boss sections.
        // Ease in, follow local activity, then leave room for a clean final punch.
        const double activity = std::clamp(.78*e.Hit.Density+.22*e.Hit.Confidence,0.,1.);
        const double gap = 2.01 - 1.38*std::pow(ramp,.60) + 1.24*tail;
        // Only shorten the desired spacing. The search still enforces reaction,
        // transition and recovery limits, including through quiet sections.
        const double pace=window.Hard ? .58-.12*activity : 1.;
        e.TargetGap = std::max(window.Gap, gap*(1.34-.57*activity)*pace*(1.-.17*e.Hit.Vocal));
        e.Phase = p;
    }
}

// Pick phrases from consecutive audible accents before the action search.
// Every member must already exist in the recording. Weak or uneven passages
// get no quota, and a missing note ends the phrase.
void FindBursts(vector<Candidate>& peaks, const JXMusicAnalysis::Result& music, const Limits& window, bool opening=false)
{
    const double start=peaks.front().Hit.Time, span=peaks.back().Hit.Time-start;
    if (span<(opening?7.:11.)) return;
    constexpr double levelStep=JXMusicAnalysis::Result::LevelStep;
    vector<float> levels=music.Levels;
    double loud=0.;
    if (!levels.empty())
    {
        auto q=levels.begin()+levels.size()*3/4;
        std::nth_element(levels.begin(),q,levels.end());
        loud=std::max(.0001,double(*q));
    }
    auto energy=[&](double t)
    {
        if (!loud) return .8;
        const int bin=int((t-window.Shift)/levelStep);
        double sum=0.;
        for (int k=bin-1;k<=bin+2;++k)
            if (k>=0 && k<int(music.Levels.size())) sum+=music.Levels[k];
        return std::clamp(sum/(4.*loud),0.,1.3);
    };
    struct Phrase
    {
        std::array<int,5> Indices{};
        int Length=0;
        double Score=0.,Color=0.;
    };
    vector<Phrase> choices;
    const int n=int(peaks.size());
    for (int i=1;i<n-2;++i)
    {
        const Candidate& c=peaks[i];
        if ((opening && c.Hit.Time-start<3.) || c.Phase<.13 || c.Phase>.83 || !c.Hit.IsBeat || c.Hit.Period<=0. ||
            c.Hit.Strength<.24f || c.Hit.Confidence<.35f) continue;
        for (double multiple : {.5,1.,1.5,2.})
        {
            const double step=c.Hit.Period*multiple;
            if (step<window.Gap-.010 || step>(opening?.99:.87)) continue;
            const double tolerance=std::min(.052,.082*step);
            Phrase group;
            int cursor=i;
            double density=0.,level=0.,fit=0.;
            for (int k=0;k<5 && cursor<n;++k)
            {
                const double expected=c.Hit.Time+k*step;
                while (cursor<n && peaks[cursor].Hit.Time<expected-tolerance) ++cursor;
                if (cursor>=n) break;
                const Candidate& next=peaks[cursor];
                const Event& e=next.Hit;
                if (std::abs(e.Time-expected)>tolerance || e.Strength<.23f || next.Phase>.865 ||
                    (k && e.Time-peaks[group.Indices[k-1]].Hit.Time<window.Gap-1.e-6)) break;
                const double volume=energy(e.Time);
                if (volume<.21) break;
                level+=volume;
                density+=e.Density;
                fit+=.36*next.Accent+.18*e.Pulse+.18*e.Percussion-.24*std::abs(e.Time-expected)/tolerance;
                group.Color+=e.Bass-e.Bright;
                group.Indices[group.Length++]=cursor++;
                if (group.Length>=3)
                {
                    // A downbeat, an increase in energy and repeated strong
                    // attacks favor a run. Four is the default, five needs drive.
                    const double drive=(.55*density+.45*level)/group.Length;
                    if (drive<.36 || (group.Length==5 && drive<.77)) continue;
                    const double contrast=level/group.Length-energy(c.Hit.Time-1.5*step);
                    group.Score=fit/group.Length+.44*drive+.24*contrast+.32*c.Hit.Downbeat+
                        (group.Length==3 ? -.24 : group.Length==5 ? .04 : 0.)-.12*step;
                    choices.push_back(group);
                }
            }
        }
    }
    std::stable_sort(choices.begin(),choices.end(),[](const Phrase& a,const Phrase& b){return a.Score>b.Score;});
    const int budget=std::clamp(int(std::round(span/(window.Hard ? (opening?6.:7.) : (opening?15.:18.)))),1,32);
    vector<Phrase> picked;
    for (const auto& p : choices)
    {
        if (int(picked.size())>=budget) break;
        const double t=peaks[p.Indices[0]].Hit.Time;
        if (std::any_of(picked.begin(),picked.end(),[&](const Phrase& other)
            { return std::abs(peaks[other.Indices[0]].Hit.Time-t)<(window.Hard ? 5. : opening ? std::clamp(.25*span,5.5,10.) : std::clamp(.30*span,6.,12.)); })) continue;
        picked.push_back(p);
    }
    std::sort(picked.begin(),picked.end(),[](const auto& a,const auto& b){return a.Indices[0]<b.Indices[0];});
    int id=0;
    bool guard=!picked.empty() && picked[0].Color>0.;
    for (const auto& p : picked)
    {
        ++id;
        for (int k=0;k<p.Length;++k)
        {
            auto& c=peaks[p.Indices[k]];
            c.Burst=guard ? id : -id;
            c.BurstIndex=k;
        }
        guard=!guard;
    }
}

// Anchor short runs to audible, equally spaced accents. Leave breathing
// room between them and reserve isolated downbeats for two-hand punches.
vector<Cue> Chairs(const vector<Candidate>& peaks, int guard, double pause,
    const JXMusicAnalysis::Result& music, const Limits& w, std::uint32_t signature)
{
    const double cutoff=peaks[guard].Hit.Time-pause;
    auto stop=std::upper_bound(peaks.begin(),peaks.begin()+guard,cutoff,
        [](double t,const Candidate& c){return t<c.Hit.Time;});
    vector<Candidate> intro(peaks.begin(),stop);
    if (intro.empty()) return {};
    const double start=intro.front().Hit.Time, span=std::max(1.,intro.back().Hit.Time-start);
    for (auto& c : intro) c.Phase=(c.Hit.Time-start)/span;
    FindBursts(intro,music,w,true);

    // Select the quieter notes in the spaces around the runs, working back
    // from the entrance cut. Never move a note away from its source transient.
    const double space=std::max(w.Hard ? .55 : 1.18,w.Gap);
    vector<int> selected;
    for (int i=int(intro.size())-1; i>=0;)
    {
        if (intro[i].Burst)
        {
            const int id=intro[i].Burst;
            while (i>=0 && intro[i].Burst==id) selected.push_back(i--);
            continue;
        }
        int left=i;
        while (left>=0 && !intro[left].Burst) --left;
        const double lower=left>=0 ? intro[left].Hit.Time+space : start;
        double next=selected.empty() ? cutoff : intro[selected.back()].Hit.Time;
        while (i>left)
        {
            int chosen=-1;
            double best=-std::numeric_limits<double>::infinity();
            for (int j=i; j>left; --j)
            {
                const auto& c=intro[j];
                if (c.Hit.Time<lower) break;
                const double dt=next-c.Hit.Time;
                if (!selected.empty() && dt<space) continue;
                const double base=2.60-.38*c.Phase-.86*c.Hit.Density-.32*c.Hit.Vocal;
                const double desired=selected.empty() ? 0. : base*(w.Hard ? .47 : 1.)+
                    (intro[selected.back()].Burst ? .34 : 0.);
                if (chosen>=0 && dt>desired+.95) break;
                const double score=c.Accent-.85*std::abs(dt-desired);
                if (score>best) {best=score; chosen=j;}
            }
            if (chosen<0) break;
            selected.push_back(chosen);
            next=intro[chosen].Hit.Time;
            i=chosen-1;
        }
        i=left;
    }
    std::reverse(selected.begin(),selected.end());
    vector<Cue> out;
    for (int i : selected)
    {
        const double t=intro[i].Hit.Time;
        out.push_back({t,Action::Chair,Mix(signature^std::uint32_t(std::llround(t*1000.)))});
    }

    // First two cues teach single punches. Keep pairs outside runs so even
    // a late first hand and its follow-up can finish before the next beat.
    const int n=int(out.size());
    const int pairs=n<4 ? 0 : std::max(1,int(std::round(n/6.5)));
    double previous=-100.;
    for (int k=0; k<pairs; ++k)
    {
        int chosen=-1;
        double best=-std::numeric_limits<double>::infinity();
        for (int j=2+k*n/pairs; j<std::min(n,2+(k+1)*n/pairs); ++j)
        {
            const auto& c=intro[selected[j]];
            if (c.Burst || c.Hit.Strength<.20f || out[j].Time-previous<5. ||
                out[j].Time-out[j-1].Time<(w.Hard?.72:1.18) || (j+1<n && out[j+1].Time-out[j].Time<(w.Hard?1.08:1.55))) continue;
            const double score=c.Accent+.38*c.Hit.Bass+.32*c.Hit.Percussion+.48*c.Hit.Downbeat+
                (j==n-1 ? .22 : 0.);
            if (score>best) {best=score; chosen=j;}
        }
        if (chosen<0) continue;
        out[chosen].Kind=Action::ChairDouble;
        previous=out[chosen].Time;
    }
    // Reserve the following subdivision for a second hand on strong accents.
    // Do this after selection so a dense run cannot crowd out every pair.
    if (w.Hard)
    {
        for (int j=int(out.size())-3;j>=2;--j)
        {
            const auto& h=intro[selected[j]].Hit;
            if (h.Strength<.48f || out[j].Time-out[j-1].Time<.68 ||
                out[j+2].Time-out[j].Time<1.10 || out[j+1].Time-out[j].Time>=1.08) continue;
            if (std::any_of(out.begin(),out.end(),[&](const Cue& other)
                { return other.Kind==Action::ChairDouble && std::abs(other.Time-out[j].Time)<7.; })) continue;
            out[j].Kind=Action::ChairDouble;
            out.erase(out.begin()+j+1);
        }
    }
    return out;
}

// Each state represents a different length of the current move sequence.
// Keep an alternative path for a guard, a punch and a two-hand accent, so a
// mandatory follow-up shield can never push a selected event off the music.
constexpr int Runs = 5;
constexpr int Count = Runs*2+1;
struct Path
{
    double Cost = std::numeric_limits<double>::infinity();
    int Previous = -1, Slot = -1, Total = 0, Guards = 0, Doubles = 0;
    double LastDouble = -100.;
};
Action Kind(int slot)
{
    return slot == 2*Runs ? Action::Double : slot < Runs ? Action::Guard : Action::Punch;
}
}

vector<Cue> Arrange(const JXMusicAnalysis::Result& music, const Limits& w, std::uint32_t signature)
{
    vector<Cue> out;
    auto peaks = Candidates(music,w);
    // Finish on an actual beat/onset, never on a trailing subdivision.
    while (!peaks.empty())
    {
        const auto& h=peaks.back().Hit;
        const bool synthetic=h.IsBeat && h.Strength<=.19f && h.Bass+h.Percussion+h.Bright==0.f;
        if (!synthetic && (h.IsBeat || h.Confidence==0.f)) break;
        peaks.pop_back();
    }
    if (peaks.size()<3) return out;
    const double available=peaks.back().Hit.Time-peaks.front().Hit.Time;
    const double recovery=std::max({1.75,w.Gap,w.PunchTail+.50});
    if (available<5.+recovery) return out;
    const double pause=std::clamp(.36*available,5.,12.);
    const int guardStart=FirstGuard(music,w,peaks,pause,recovery);
    if (guardStart<0) return out;
    auto chairs=Chairs(peaks,guardStart,pause,music,w,signature);
    if (chairs.empty()) return out;
    peaks.erase(peaks.begin(),peaks.begin()+guardStart);
    BossPacing(peaks,w);
    FindBursts(peaks,music,w);
    const int n = static_cast<int>(peaks.size());
    vector<std::array<Path,Count>> table(n);
    const double start = peaks.front().Hit.Time, end = peaks.back().Hit.Time;
    const int targetDoubles = end-start < 10. ? 0 : std::max(1, int(std::round((end-start)/(w.Hard?16.:22.5))));
    auto timbre = [](const Event& h){ return .53*(h.Bright-h.Bass)+.28*h.Percussion; };
    // Contrast with the local instrumentation, not a global bass threshold.
    int bandBegin=0, bandEnd=0;
    double bandTotal=0.;
    for (int i=0; i<n; ++i)
    {
        const auto& c = peaks[i];
        const double time = c.Hit.Time;
        const double target = .5+.44*c.Phase;
        // Let the parts follow contrasting drum and melodic accents. A quiet
        // deterministic tie-breaker varies the motif on uniform click tracks.
        while (bandEnd<n && peaks[bandEnd].Hit.Time<=time+6.) bandTotal+=timbre(peaks[bandEnd++].Hit);
        while (bandBegin<i && peaks[bandBegin].Hit.Time<time-6.) bandTotal-=timbre(peaks[bandBegin++].Hit);
        const double color = timbre(c.Hit)-bandTotal/(bandEnd-bandBegin)
            + .19*(double(Mix(signature ^ std::uint32_t(i))%1024u)/512.-1.);
        const double weight = .62*c.Accent+.15*c.Hit.Bass+.18*c.Hit.Percussion;
        if (i==0)
        {
            auto& first = table[i][0];
            first.Cost = (time-start)*.92-weight;
            first.Total = first.Guards = 1;
        }
        bool linked = false;
        for (int j=i-1; j>=0; --j)
        {
            const auto& prev = peaks[j];
            const double dt = time-prev.Hit.Time;
            if (dt < w.Gap-.000001) continue;
            // Bridge a rest from the last playable event. A tiny pickup just before
            // silence may itself be unplayable; it must not disconnect the next verse.
            if (dt > 4.2 && linked) break;
            const bool chain=c.Burst && c.Burst==prev.Burst && c.BurstIndex==prev.BurstIndex+1;
            const double desired = chain ? dt : .5*(prev.TargetGap+c.TargetGap);
            const double ratio = std::min(dt,4.2)/desired;
            const double early = std::max(.0,1.-ratio);
            const double late = std::max(.0,ratio-1.);
            const double cost = (w.Hard?.26:.50) + 4.8*early*early + 3.65*late*late - .58*c.Accent;
            for (int k=0; k<Count; ++k)
            {
                const Path& p = table[j][k];
                if (!p.Total) continue;
                const auto last = Kind(k);
                for (Action action : {Action::Guard,Action::Punch,Action::Double})
                {
                    const bool guard = action==Action::Guard, heavy = action==Action::Double;
                    const bool same = guard == (last==Action::Guard);
                    // Reserve a full reaction window for the ordinary finishing punch.
                    if (i==n-1 && (action!=Action::Punch || dt<recovery)) continue;
                    // Consecutive punches can be fast. Never schedule a sword
                    // through a preceding punch or a second unresolved double.
                    if (last==Action::Double && (!guard || dt<w.HeavyGap || dt>2.*w.HeavyGap)) continue;
                    if (last==Action::Punch && guard && dt<w.PunchTail+.50) continue;
                    if (last==Action::Guard && guard && dt<.55 && !(chain && c.Burst>0)) continue;
                    if (last==Action::Guard && !guard && dt<.55) continue;
                    if (heavy && (c.Phase<.23 || c.Phase>.855 || time-start<4. ||
                        time-p.LastDouble<7.5 || p.Doubles>=targetDoubles || end-time<w.HeavyGap ||
                        (last==Action::Guard && dt<.8) || (last==Action::Punch && dt<.54))) continue;
                    if (c.Phase<.105 && dt<std::min(1.20,desired*.76)) continue;
                    const int run = same ? (k%Runs)+2 : 1;
                    const int slot = heavy ? 2*Runs : (guard?0:Runs)+std::min(Runs,run)-1;
                    const int guards = p.Guards+int(guard);
                    const double balance = guards-(p.Total+1)*.44;
                    // The long recovery after a double replaces ordinary pulse
                    // spacing. Otherwise a fast chorus would suppress every double.
                    const double transition = last==Action::Double ?
                        .5+2.4*std::pow((dt-w.HeavyGap)/w.HeavyGap,2.)-.58*c.Accent : cost;
                    double score = p.Cost+transition+.13*std::max(0.,std::abs(balance)-.65);
                    const bool phrase=c.Burst && !heavy && (c.Burst>0)==guard;
                    if (phrase) score-=.72;
                    if (chain && phrase && last==action) score-=.82;
                    if (run>3 && !(chain && phrase)) score += .15*(run-3);
                    if (run>Runs) score += 1.07;
                    if (!same && k%Runs==0 && p.Total>1) score += .055;
                    score += guard ? color : -color;
                    const double due = (c.Phase-.22)/.62*targetDoubles;
                    if (heavy)
                    {
                        const double dist = due-(p.Doubles+.5);
                        score += 1.6*dist*dist - 1.9 - weight - .48*c.Hit.Downbeat;
                    }
                    else if (due > p.Doubles+.68 && c.Phase < .88)
                        score += std::min(.50, .38*(due-p.Doubles-.78));
                    if (c.Phase>.965 && guard) score += target;
                    linked = true;
                    Path& entry = table[i][slot];
                    if (score < entry.Cost)
                        entry={score,j,k,p.Total+1,guards,p.Doubles+int(heavy),heavy?time:p.LastDouble};
                }
            }
        }
    }
    int finalIndex=n-1, finalSlot=-1;
    double best=std::numeric_limits<double>::infinity();
    for (int k=Runs; k<2*Runs; ++k)
    {
        const Path& p=table[finalIndex][k];
        const double score=p.Cost + .65*std::abs(p.Guards-.44*p.Total) + 1.8*(targetDoubles-p.Doubles);
        if (score<best) {best=score; finalSlot=k;}
    }
    if (finalSlot<0) return {};
    while (finalIndex>=0)
    {
        const Path& p=table[finalIndex][finalSlot];
        const double time=peaks[finalIndex].Hit.Time;
        out.push_back({time,Kind(finalSlot),Mix(signature^std::uint32_t(std::llround(time*1000.)))});
        finalIndex=p.Previous;
        finalSlot=p.Slot;
    }
    std::reverse(out.begin(),out.end());
    ScheduleReleases(music,w,out);
    chairs.insert(chairs.end(),out.begin(),out.end());
    return chairs;
}

void ScheduleReleases(const JXMusicAnalysis::Result& music,const Limits& w,vector<Cue>& out)
{
    double previousRelease=-100.;
    for (std::size_t i=0; i<out.size(); ++i)
    {
        Cue& cue=out[i];
        if (cue.Kind!=Action::Guard) continue;
        // Fit the wind-up and player contact separately from the musical guard.
        // Prefer a real preceding pulse, respecting the preceding action's tail.
        const double afterPunch = i && out[i-1].Kind!=Action::Guard ? out[i-1].Time+w.PunchTail : -100.;
        const double earliest = std::max({cue.Time-1.48, afterPunch, previousRelease+.49});
        const double latest = cue.Time-.50;
        double launch = std::clamp(cue.Time-.96,std::min(earliest,latest),latest);
        double distance = 10.;
        auto it=std::lower_bound(music.Beats.begin(),music.Beats.end(),earliest-w.Shift,
            [](const Event& a, double t){return a.Time<t;});
        for (;it!=music.Beats.end() && it->Time+w.Shift<=latest;++it)
        {
            const double d=std::abs(it->Time+w.Shift-(cue.Time-.96));
            if (d<distance) { distance=d; launch=it->Time+w.Shift; }
        }
        previousRelease=cue.Release=launch;
    }
}
}
