#include <juce_audio_utils/juce_audio_utils.h>
#include <juce_gui_extra/juce_gui_extra.h>
#include "BinaryData.h"
using namespace juce;

struct Patch {
    float bpm=.5f,cut=.6f,res=.2f,fm=.03f,drive=.03f,lfo=.15f,depth=.25f,glitch=0,chaos=0,space=.5f,stretch=.5f,gate=.6f,swing=0,vol=.7f;
    float attack=.012f, release=.15f, table[2048]={};
    int notes[16][15]={}, count[16]={}, base=36; bool mute[16]={}, playing=false;
};
struct Voice { bool on=false; int age=0,a=1,len=1; float p1=0,p2=0,pm=0,f=0,level=0,decay=0; };

class Synth : public AudioProcessor {
public:
    Synth() : AudioProcessor(BusesProperties().withOutput("Out",AudioChannelSet::stereo(),true)) {}
    std::atomic<int> audition{-1}, shownStep{-1};
    float scope[1024]={}; std::atomic<int> scopePos{0};

    void load(const String& json) {
        auto v=JSON::parse(json); if(!v.isObject()) return;
        Patch n; auto k=v["val"];
        #define G(x) n.x=(float)(double)k[#x];
        G(bpm)G(cut)G(res)G(fm)G(drive)G(lfo)G(depth)G(glitch)G(chaos)G(space)G(stretch)G(gate)G(swing)G(vol)
        n.attack=jmax(.012f,(float)(double)v["env"][0]); n.release=jmax(.12f,(float)(double)v["env"][1]);
        n.base=(int)v["base"]; n.playing=(bool)v["playing"];
        for(int i=0;i<16;++i){ n.mute[i]=(bool)v["mute"][i];
            if(auto* a=v["notes"][i].getArray()){ n.count[i]=jmin(15,a->size()); for(int j=0;j<n.count[i];++j) n.notes[i][j]=(int)a->getReference(j); } }
        float peak=1e-6f;
        if(auto* h=v["tone"].getArray()) for(int i=0;i<2048;++i){ float s=0;
            for(int j=0;j<h->size();++j) s+=(float)(double)h->getReference(j)*std::sin(MathConstants<float>::twoPi*(j+1)*i/2048.f);
            n.table[i]=s; peak=jmax(peak,std::abs(s)); }
        for(auto& s:n.table) s/=peak;
        { const SpinLock::ScopedLockType l(lock); patch=n; }
        const ScopedLock l(stateLock); saved=json;
    }
    String state() { const ScopedLock l(stateLock); return saved; }

    void prepareToPlay(double r,int) override { sr=(float)r; reverb.setSampleRate(r); reverb.reset();
        delay.setSize(2,(int)r*2); delay.clear(); dpos=0; for(auto& v:voices) v.on=false; }
    void releaseResources() override {}

    void processBlock(AudioBuffer<float>& out, MidiBuffer& midi) override {
        ScopedNoDenormals nd; out.clear();
        for(const auto m:midi){ auto msg=m.getMessage();
            if(msg.isNoteOn()){ if(held++==0){ step=0; wait=0; } key=msg.getNoteNumber(); }
            else if(msg.isNoteOff()) held=jmax(0,held-1);
            else if(msg.isAllNotesOff()) held=0; }
        const SpinLock::ScopedLockType l(lock); const auto& p=patch;
        float bpm=160+p.bpm*80;
        if(auto* head=getPlayHead()) if(auto pos=head->getPosition()) if(pos->getIsPlaying()) if(auto b=pos->getBpm()) bpm=(float)*b;
        const int a=audition.exchange(-1); if(a>=0) start(a,0,.4f,p);
        const float mults[]={.5f,.75f,1,1.5f,2}; const float dur=15/bpm*mults[jlimit(0,4,roundToInt(p.stretch*4))];
        const bool run=p.playing||held>0;
        const int dlen=delay.getNumSamples(), dt=jlimit(1,dlen-1,(int)(45/bpm*sr));
        const float k=.01f+p.drive*12, norm=.7f/std::tanh(k), q=std::pow(10.f,p.res*.3f);
        Reverb::Parameters rp; rp.roomSize=.85f; rp.damping=.4f; rp.wetLevel=.35f; rp.dryLevel=0; reverb.setParameters(rp);
        for(int offset=0; offset<out.getNumSamples(); offset+=512){
            const int n=jmin(512,out.getNumSamples()-offset); float wl[512], wr[512];
            auto* L=out.getWritePointer(0,offset); auto* R=out.getWritePointer(1,offset);
            for(int i=0;i<n;++i){
                if(run && --wait<=0){ trigger(p,dur); wait+=(int)(dur*sr); ++step; }
                float x=0;
                for(auto& v:voices){ if(!v.on) continue; if(v.age<0){ ++v.age; continue; }
                    if(v.age<v.a) v.level=.11f*v.age/v.a; else if(v.age>v.len) v.level*=v.decay;
                    const float mod=v.f*p.fm*1.5f*p.table[(int)(v.pm*2047)];
                    x+=v.level*(p.table[(int)(v.p1*2047)]+p.table[(int)(v.p2*2047)]);
                    advance(v.p1,(v.f*.99769f+mod)/sr); advance(v.p2,(v.f*1.00231f+mod)/sr); advance(v.pm,v.f*2/sr);
                    if(++v.age>v.len && v.level<.0002f) v.on=false; }
                if((ctl++&15)==0){ advance(lfoPhase,16*.1f*std::pow(200.f,p.lfo)/sr);
                    const float fc=jmin(sr*.45f,80*std::pow(150.f,p.cut)*std::pow(2.f,3*p.depth*std::sin(MathConstants<float>::twoPi*lfoPhase)));
                    g=std::tan(MathConstants<float>::pi*fc/sr); }
                const float hp=(x-(1/q+g)*s1-s2)/(1+g/q+g*g), bp=g*hp+s1, lp=g*bp+s2; s1=g*hp+bp; s2=g*bp+lp;
                const float y=std::tanh(k*lp)*norm;
                const float echo=delay.getSample(0,(dpos-dt+dlen)%dlen);
                delay.setSample(0,dpos,y*p.space*.9f+echo*p.space*.65f); dpos=(dpos+1)%dlen;
                L[i]=R[i]=y+echo; wl[i]=wr[i]=y*p.space*.9f;
            }
            reverb.processStereo(wl,wr,n);
            for(int i=0;i<n;++i){
                L[i]=std::tanh((L[i]+wl[i])*p.vol*.6f); R[i]=std::tanh((R[i]+wr[i])*p.vol*.6f);
                const int s=scopePos.load(); scope[s]=L[i]; scopePos=(s+1)%1024; }
        }
        if(!run){ shownStep=-1; step=0; wait=0; }
    }
    AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override { return true; }
    const String getName() const override { return "Escape Matrix"; }
    bool acceptsMidi() const override { return true; }
    bool producesMidi() const override { return false; }
    double getTailLengthSeconds() const override { return 4; }
    int getNumPrograms() override { return 1; }
    int getCurrentProgram() override { return 0; }
    void setCurrentProgram(int) override {}
    const String getProgramName(int) override { return {}; }
    void changeProgramName(int,const String&) override {}
    void getStateInformation(MemoryBlock& d) override { auto s=state(); d.replaceAll(s.toRawUTF8(),s.getNumBytesAsUTF8()); }
    void setStateInformation(const void* d,int n) override { load(String::fromUTF8((const char*)d,n)); }
private:
    static void advance(float& ph,float inc){ ph+=inc; ph-=std::floor(ph); }
    void start(int note,int wait_,float length,const Patch& p){
        for(auto& v:voices) if(!v.on){ v=Voice(); v.on=true; v.age=-wait_;
            v.f=(float)MidiMessage::getMidiNoteInHertz(note);
            v.a=jmax(1,(int)(p.attack*sr)); v.len=jmax(v.a,(int)(length*sr));
            v.decay=std::exp(-4/(p.release*sr)); return; }
    }
    void trigger(const Patch& p,float dur){
        const int i=step%16; shownStep=i; if(p.mute[i]) return;
        const int shift=held>0?key-p.base:0;
        const int swing=(i%2)?(int)(p.swing*dur*.4f*sr):0;
        for(int j=0;j<p.count[i];++j){
            const int hits=rnd.nextFloat()<p.glitch?2+rnd.nextInt(5):1;
            const int note=p.base+shift+p.notes[i][j]+(rnd.nextFloat()<p.chaos*.5f?12:0);
            for(int h=0;h<hits;++h) start(note,swing+(int)(h*dur*sr/hits),dur/hits*(.2f+p.gate*.8f),p);
        }
    }
    Patch patch; SpinLock lock; CriticalSection stateLock; String saved;
    Voice voices[96]; Random rnd; Reverb reverb; AudioBuffer<float> delay;
    float sr=44100,g=.1f,s1=0,s2=0,lfoPhase=0; int step=0,wait=0,held=0,key=36,dpos=0,ctl=0;
};

class Editor : public AudioProcessorEditor, private Timer {
public:
    explicit Editor(Synth& s) : AudioProcessorEditor(s), synth(s), web(options()) {
        addAndMakeVisible(web); setResizable(true,true); setSize(780,820);
        web.goToURL(WebBrowserComponent::getResourceProviderRoot()); startTimerHz(30);
    }
    void resized() override { web.setBounds(getLocalBounds()); }
private:
    WebBrowserComponent::Options options(){
        return WebBrowserComponent::Options{}
            .withBackend(WebBrowserComponent::Options::Backend::webview2)
            .withWinWebView2Options(WebBrowserComponent::Options::WinWebView2{}
                .withUserDataFolder(File::getSpecialLocation(File::tempDirectory).getChildFile("EscapeMatrix")))
            .withNativeIntegrationEnabled()
            .withEventListener("state",[this](var v){ synth.load(v.toString()); })
            .withEventListener("audition",[this](var v){ synth.audition=(int)v; })
            .withEventListener("ready",[this](var){ web.emitEventIfBrowserIsVisible("restore",synth.state()); })
            .withResourceProvider([](const String&) -> std::optional<WebBrowserComponent::Resource> {
                auto* d=reinterpret_cast<const std::byte*>(BinaryData::ui_html);
                return WebBrowserComponent::Resource{ std::vector<std::byte>(d,d+BinaryData::ui_htmlSize), "text/html" };
            });
    }
    void timerCallback() override {
        Array<var> wave; const int pos=synth.scopePos;
        for(int i=0;i<1024;++i) wave.add(synth.scope[(pos+i)%1024]);
        auto* o=new DynamicObject(); o->setProperty("wave",wave);
        o->setProperty("step",synth.shownStep.load()); o->setProperty("sr",synth.getSampleRate());
        web.emitEventIfBrowserIsVisible("frame",var(o));
    }
    Synth& synth; WebBrowserComponent web;
};
AudioProcessorEditor* Synth::createEditor(){ return new Editor(*this); }
AudioProcessor* JUCE_CALLTYPE createPluginFilter(){ return new Synth(); }
