// SPDX-License-Identifier: GPL-3.0-or-later
#define VITALEON_TEST 1
#include "../src/Vitaleon.cpp"
#include "../src/engine/synth_lfo.h"
#include <iostream>
#include <sstream>
#include <new>
MPC_PLUGIN_ENTRY(Vitaleon)
static thread_local bool audit=false;
static thread_local size_t allocations=0;
static std::atomic<unsigned> displayUpdates{0};
static std::atomic<size_t> selectedCache{0},loadedCache{0};
static std::atomic<bool> displayOnAudio{false};
static std::atomic<int> automatedTarget{-1};
static std::atomic<unsigned> readoutUpdates{0};
static std::atomic<unsigned> proxyAnnouncements{0},slotAnnouncements{0},displayAnnouncements{0};
static std::atomic<unsigned> automateCalls{0}; // every audioMasterAutomate, whatever the parameter
static std::atomic<int> cachedProgramCount{0};
static std::atomic<bool> validReentrantNames{true};
static AEffect displayEffect{};
static VstIntPtr displayHost(AEffect* effect,VstInt32 opcode,VstInt32 index,VstIntPtr,void*,float){
   if(opcode==audioMasterAutomate){automateCalls.fetch_add(1);const auto& p=static_cast<mpc::Plugin*>(effect->object)->param(index);if(p.id.find("_slot_")!=std::string::npos)slotAnnouncements.fetch_add(1);if(p.automatable)automatedTarget.store(index);else{readoutUpdates.fetch_add(1);if(p.id.rfind("ui_knob_",0)==0)proxyAnnouncements.fetch_add(1);if(p.id.rfind("display_",0)==0)displayAnnouncements.fetch_add(1);}}
 if(opcode==audioMasterUpdateDisplay){
  if(audit)displayOnAudio.store(true);
  auto* plugin=static_cast<mpc::Plugin*>(effect->object);
  if(effect->dispatcher){for(int i=0;i<effect->numPrograms;++i){char name[256]{};auto ok=effect->dispatcher(effect,effGetProgramNameIndexed,i,0,name,0);if(!ok||!name[0])validReentrantNames.store(false);}cachedProgramCount.store(effect->numPrograms);}
  for(int p=0;p<plugin->numParams();++p){
   if(plugin->param(p).id=="library_selected_0")selectedCache.store(std::hash<std::string>{}(plugin->displayText(p)));
   // Reentrant string queries acquire the synth state mutex: the notification
   // must happen outside it, not from setLoadStatus while loading.
   if(plugin->param(p).id=="library_loaded_0")loadedCache.store(std::hash<std::string>{}(plugin->displayText(p)));
  }
  displayUpdates.fetch_add(1);
 }
 return opcode==audioMasterVersion?2400:opcode==audioMasterUpdateDisplay?1:0;
}
void* operator new(size_t n){if(audit)++allocations;if(void* p=std::malloc(n?n:1))return p;throw std::bad_alloc();}
void* operator new[](size_t n){return ::operator new(n);}
void operator delete(void* p)noexcept{std::free(p);}void operator delete[](void* p)noexcept{std::free(p);}
void operator delete(void* p,size_t)noexcept{std::free(p);}void operator delete[](void* p,size_t)noexcept{std::free(p);}
// The skin nests its pages inside containers, so a component is looked up by
// walking the whole document instead of one level of the tab list.
static bool skinHasComponent(const nlohmann::json& node,const std::string& name){
  if(node.is_object()){auto it=node.find("name");if(it!=node.end()&&it->is_string()&&*it==name)return true;
    for(auto member=node.begin();member!=node.end();++member)if(skinHasComponent(member.value(),name))return true;
    return false;}
  if(node.is_array()){for(const auto& item:node)if(skinHasComponent(item,name))return true;}
  return false;
}
int main(int argc,char** argv){
 if(argc>1&&std::string(argv[1])=="--native-bank"){
  AEffect* e=VSTPluginMain(displayHost);auto* p=static_cast<Vitaleon*>(e->object);
  auto d=[&](int op,int ix=0,VstIntPtr val=0,void* ptr=nullptr,float opt=0){return e->dispatcher(e,op,ix,val,ptr,opt);};
  d(effOpen);d(effSetSampleRate,0,0,nullptr,44100);d(effSetBlockSize,0,512);d(effMainsChanged,0,1);
  float l[512]{},r[512]{};float* out[]={l,r};int loaded=0,rejected=0,failed=0;std::set<std::string> names;
  int status=-1;for(int i=0;i<p->numParams();++i)if(p->param(i).id=="load_status")status=i;
  std::cout<<"native_program_count="<<e->numPrograms<<std::endl;
  for(int i=0;i<e->numPrograms;++i){char name[256]{};d(effGetProgramNameIndexed,i,0,name);std::string text=name;if(!names.insert(text).second||text.size()>24)++failed;try{nlohmann::json(text).dump();}catch(...){++failed;}
   d(effSetProgram,0,i);for(int n=0;n<30000&&p->busy();++n){e->processReplacing(e,nullptr,out,128);std::this_thread::sleep_for(std::chrono::milliseconds(1));}
   if(p->busy()){++failed;std::cout<<"FAIL timeout "<<text<<std::endl;continue;}
   if(p->getInt(status)==2){++rejected;std::cout<<"REJECTED "<<text<<" : "<<p->displayText(status)<<std::endl;continue;}
   VstMidiEvent note{};note.type=kVstMidiType;note.byteSize=sizeof(note);note.midiData[0]=char(0x90);note.midiData[1]=60;note.midiData[2]=90;VstEvents events{};events.numEvents=1;events.events[0]=reinterpret_cast<VstEvent*>(&note);d(effProcessEvents,0,0,&events);
   double energy=0;bool finite=true;for(int n=0;n<80;++n){e->processReplacing(e,nullptr,out,128);for(int j=0;j<128;++j){finite&=std::isfinite(l[j])&&std::isfinite(r[j]);energy+=l[j]*l[j]+r[j]*r[j];}}
   if(!finite)++failed;else ++loaded;std::cout<<(finite?"LOADED ":"FAIL audio ")<<i<<" "<<text<<" energy="<<energy<<std::endl;
  }
  std::cout<<"loaded="<<loaded<<" rejected="<<rejected<<" failed="<<failed<<std::endl;d(effMainsChanged,0,0);d(effClose);return failed||!loaded?1:0;
 }
 int failures=0;auto check=[&](bool ok,const std::string& name){std::cout<<(ok?"PASS ":"FAIL ")<<name<<std::endl;if(!ok)++failures;};
 if(argc>1&&std::string(argv[1])=="--no-content"){
  // A plugin without any installed sound (a build from source): one "Init" program.
  AEffect* e=VSTPluginMain(displayHost);auto* p=static_cast<Vitaleon*>(e->object);
  auto d=[&](int op,int ix=0,VstIntPtr val=0,void* ptr=nullptr,float opt=0){return e->dispatcher(e,op,ix,val,ptr,opt);};
  d(effOpen);d(effSetSampleRate,0,0,nullptr,44100);d(effSetBlockSize,0,512);d(effMainsChanged,0,1);
  float l[512]{},r[512]{};float* out[]={l,r};char name[256]{};d(effGetProgramNameIndexed,0,0,name);
  auto wait=[&]{for(int n=0;n<10000&&p->busy();++n){e->processReplacing(e,nullptr,out,128);std::this_thread::sleep_for(std::chrono::milliseconds(1));}};
  auto energy=[&]{VstMidiEvent note{};note.type=kVstMidiType;note.byteSize=sizeof(note);note.midiData[0]=char(0x90);note.midiData[1]=60;note.midiData[2]=100;VstEvents events{};events.numEvents=1;events.events[0]=reinterpret_cast<VstEvent*>(&note);d(effProcessEvents,0,0,&events);
   double sum=0;for(int n=0;n<80;++n){e->processReplacing(e,nullptr,out,128);for(int j=0;j<128;++j)sum+=l[j]*l[j]+r[j]*r[j];}return sum;};
  wait();check(e->numPrograms==1&&std::string(name)=="Init"&&d(effGetProgram)==0,"plugin without sounds offers exactly one Init program");
  // The Init state of every parameter, for tools/generate_surface.py (tools/init-values.json).
  if(argc>2){nlohmann::json values=nlohmann::json::array();for(int i=0;i<p->numParams();++i)values.push_back({{"index",i},{"name",p->testDeclaredName(i)},{"value",p->getNormalised(i)},{"display",p->displayText(i)}});std::ofstream file(argv[2]);file<<values.dump(1);}
  check(energy()>1e-6,"plugin without sounds plays its default sound");
  int cutoff=p->controlIndex("filter_1_cutoff");float before=p->get(cutoff);p->set(cutoff,before==20?30.0f:20.0f);d(effSetProgram,0,0);wait();
  int loaded=-1;for(int i=0;i<p->numParams();++i)if(p->param(i).id=="library_loaded_0")loaded=i;
  check(p->get(cutoff)==before&&p->displayText(loaded)=="Init"&&energy()>1e-6,"selecting Init resets the controls and still plays");
  // Random preset with nothing installed: say so instead of loading the empty slot.
  int randomButton=-1,statusIndex=-1;for(int i=0;i<p->numParams();++i){if(p->param(i).id=="library_random")randomButton=i;if(p->param(i).id=="load_status")statusIndex=i;}
  if(randomButton>=0)p->set(randomButton,1);wait();
  check(randomButton>=0&&statusIndex>=0&&p->getInt(statusIndex)==2&&p->displayText(loaded)=="Init","random preset without installed sounds reports instead of loading");
  d(effMainsChanged,0,0);d(effClose);return failures?1:0;
 }
 {
  vital::Wavetable oldPath(257),prepared(257),target(257);
  WavetableCreator a(&oldPath);a.initPredefinedWaves();auto json=a.stateToJson();a.jsonToState(json);a.render();
  WavetableCreator b(&prepared);b.jsonToState(json);
  int version=target.getVersion();target.adoptPrepared(prepared);
  auto* x=oldPath.getAllData();auto* y=target.getAllData();int frames=x->num_frames;
  bool identical=frames==y->num_frames&&x->frequency_ratio==y->frequency_ratio&&x->sample_rate==y->sample_rate;
  identical&=std::memcmp(x->wave_data.get(),y->wave_data.get(),frames*sizeof(float)*vital::Wavetable::kWaveformSize)==0;
  for(int f=0;f<frames;++f){size_t bytes=sizeof(vital::poly_float)*vital::Wavetable::kPolyFrequencySize;
   identical&=std::memcmp(x->frequency_amplitudes[f],y->frequency_amplitudes[f],bytes)==0;
   identical&=std::memcmp(x->normalized_frequencies[f],y->normalized_frequencies[f],bytes)==0;
   identical&=std::memcmp(x->phases[f],y->phases[f],bytes)==0;
  }
  check(identical,"prepared transfer preserves every waveform and spectral data byte");
  check(target.getVersion()!=version&&target.getName()==oldPath.getName()&&target.isShepardTable()==oldPath.isShepardTable(),"prepared transfer invalidates oscillator cache and preserves metadata");
 }
 for(bool control:{false,true}){
  LineGenerator curve;curve.setNumPoints(4);curve.setPoint(0,{0,1});curve.setPoint(1,{.25f,.3f});curve.setPoint(2,{.6f,.8f});curve.setPoint(3,{1,0});curve.render();
  vital::SynthLfo lfo(&curve);lfo.setSampleRate(1000);lfo.setControlRate(control);
  std::array<vital::Output,vital::SynthLfo::kNumInputs> in;for(int i=0;i<int(in.size());++i)lfo.plug(&in[i],i);
  in[vital::SynthLfo::kSyncType].buffer[0]=vital::SynthLfo::kPointCycle;in[vital::SynthLfo::kPhase].buffer[0]=.83f;
  auto trigger=[&](vital::SynthLfo& target){in[vital::SynthLfo::kNoteTrigger].trigger_value=vital::poly_float(vital::kVoiceOn,vital::kVoiceOn,0,0);target.process(1);in[vital::SynthLfo::kNoteTrigger].clearTrigger();return vital::utils::decodePhaseAndVoice(target.output(vital::SynthLfo::kOscPhase)->buffer[0]).first[0];};
  bool ok=std::abs(trigger(lfo))<1e-5;
  std::unique_ptr<vital::SynthLfo> clone(static_cast<vital::SynthLfo*>(lfo.clone()));
  ok&=std::abs(trigger(*clone)-.25f)<1e-5&&std::abs(trigger(lfo)-.6f)<1e-5;
  in[vital::SynthLfo::kFrequency].buffer[0]=8;for(int i=0;i<8;++i)lfo.process(32);
  float end=vital::utils::decodePhaseAndVoice(lfo.output(vital::SynthLfo::kOscPhase)->buffer[0]).first[0];ok&=std::abs(end-1)<1e-4;
  check(ok,control?"Point Cycle control-rate segments, shared cursor and endpoint":"Point Cycle audio-rate segments, shared cursor and endpoint");
  lfo.resetPointCycle();curve.setPoint(2,{.25f,.8f});curve.render();in[vital::SynthLfo::kFrequency].buffer[0]=0;
  ok=std::abs(trigger(lfo))<1e-5&&std::abs(trigger(lfo)-.25f)<1e-5&&std::abs(trigger(lfo))<1e-5;
  check(ok,"Point Cycle skips duplicate-time segments");
 }
 // The engine checks start from the Init state; the start sound is checked through the VST entry point below.
 auto synth=std::make_unique<Vitaleon>();synth->testNoStartSound();synth->prepare(44100,512);
 displayEffect.object=synth.get();synth->effect_=&displayEffect;synth->host_=displayHost;
 auto id=[&](const std::string& name){for(int i=0;i<synth->numParams();++i)if(synth->param(i).id==name)return i;throw std::runtime_error("Missing parameter "+name);};
 auto byName=[&](const std::string& name){for(int i=0;i<synth->numParams();++i)if(synth->param(i).name==name)return i;throw std::runtime_error("Missing parameter named "+name);};
 // 0.3.34 (user report): the Force tab bar writes no page, so the first tap on a tab
 // reaches the plugin only after the host has painted it. Every group's Q-Link slots
 // must therefore already carry its default page's values at load, or OSC 1's level
 // fader shows the 0 its slot was created with.
 {const int level=synth->controlIndex("osc_1_level"),frame=synth->controlIndex("osc_1_wave_frame"),cutoff=synth->controlIndex("filter_1_cutoff");
  check(std::abs(synth->getNormalised(id("ui_g1_slot_1"))-synth->getNormalised(level))<1e-6&&
        std::abs(synth->getNormalised(id("ui_g1_slot_0"))-synth->getNormalised(frame))<1e-6,
        "a fresh plugin already carries the oscillator's SOUND values in its slots");
  check(std::abs(synth->getNormalised(id("ui_g2_slot_0"))-synth->getNormalised(cutoff))<1e-6,
        "every group's slots are filled at load, not only the visible tab's");}
 float left[512]{},right[512]{};float* outputs[]={left,right};mpc::ProcessContext ctx;ctx.outputs=outputs;ctx.numOutputs=2;ctx.numFrames=128;
 bool finite=true;auto render=[&]{mpc::ScopedDenormalsOff denormals;audit=true;synth->process(ctx);audit=false;for(int i=0;i<ctx.numFrames;++i)finite&=std::isfinite(left[i])&&std::isfinite(right[i]);};
 auto settle=[&]{ctx.numMidiEvents=0;for(int i=0;i<10000&&synth->busy();++i){render();std::this_thread::sleep_for(std::chrono::milliseconds(1));}check(!synth->busy(),"asset service settled");};
 std::array<mpc::MidiEvent,8> notes;for(int i=0;i<8;++i)notes[i]=mpc::MidiEvent::noteOn(0,48+i,90);ctx.midi=notes.data();ctx.numMidiEvents=8;render();ctx.numMidiEvents=0;
 float peak=0;for(int b=0;b<100;++b){render();for(float x:left)peak=std::max(peak,std::abs(x));}check(peak>1e-5f,"full graph produces sound");
 synth->set(id("edit_env"),3);synth->set(id("edit_env_attack"),.7f);check(std::abs(synth->get(synth->controlIndex("env_3_attack"))-.7f)<1e-5,"envelope proxy edits selected envelope");
 synth->set(synth->controlIndex("env_3_sustain"),.123f);check(std::abs(synth->get(id("edit_env_sustain"))-.123f)<1e-5,"canonical edits refresh selected proxy");
 float previousAttack=synth->getNormalised(synth->controlIndex("env_1_attack"));
 synth->setNormalised(id("home_3"),.5f);
 check(std::abs(synth->getNormalised(synth->controlIndex("env_1_attack"))-.5f)<1e-5&&std::abs(synth->get(synth->controlIndex("env_3_attack"))-.7f)<1e-5,"overview attack edits amplitude envelope, not editor selection");
 synth->setNormalised(id("home_3"),previousAttack);
 synth->setNormalised(id("home_5"),1);check(synth->getInt(synth->controlIndex("osc_1_unison_voices"))==16,"overview unison reaches full-engine range");synth->setNormalised(id("home_5"),0);
 auto choice=[&](int p,const std::string& value){const auto& choices=synth->param(p).choices;for(size_t i=0;i<choices.size();++i)if(choices[i]==value)return float(i);throw std::runtime_error("Choice missing: "+value);};
 // Deterministically place an audio-block refresh between the host's atomic
 // parameter store and its parameterChanged callback. Rereading a proxy here
 // loses the gesture; the callback's supplied plain value is authoritative.
 auto interleavedEdit=[&](int proxy,float normalized){
  synth->publishNormalised(proxy,normalized);render();
  synth->parameterChanged(proxy,synth->param(proxy).toPlain(normalized));
 };
 interleavedEdit(id("home_1"),.82f);
 check(std::abs(synth->getNormalised(synth->controlIndex("filter_1_cutoff"))-.82f)<1e-5,"HOME cutoff survives audio refresh during host gesture");
 interleavedEdit(id("edit_env_attack"),.61f);
 check(std::abs(synth->getNormalised(synth->controlIndex("env_3_attack"))-.61f)<1e-5,"envelope gesture survives audio refresh");
 synth->set(id("advanced_parameter"),0);interleavedEdit(id("advanced_value"),.37f);
 check(std::abs(synth->getNormalised(synth->controlIndex(synth->param(id("advanced_parameter")).choices[0]))-.37f)<1e-5,"advanced gesture survives audio refresh");
 synth->set(id("route_1_source"),choice(id("route_1_source"),"lfo_1"));synth->set(id("route_1_destination"),choice(id("route_1_destination"),"osc_1_wave_frame"));
 synth->set(byName("modulation 1 amount"),.8f);settle();
 float min=1,max=0;for(int b=0;b<700;++b){render();float p=synth->get(id("display_position_0"));min=std::min(min,p);max=std::max(max,p);}check(max-min>.1f,"wavetable display follows actual LFO modulation");std::cout<<"frame_display_min="<<min<<" max="<<max<<std::endl;
 if(argc>2){nlohmann::json values=nlohmann::json::array();for(int i=0;i<synth->numParams();++i)values.push_back({{"id",synth->param(i).id},{"name",synth->testDeclaredName(i)},{"index",i},{"value",synth->getNormalised(i)},{"display",synth->displayText(i)}});std::ofstream file(argv[2]);file<<values.dump(2);}
 for(const char* fx:{"chorus_on","compressor_on","delay_on","distortion_on","eq_on","filter_fx_on","flanger_on","phaser_on","reverb_on"}){synth->set(synth->controlIndex(fx),1);for(int b=0;b<12;++b)render();synth->set(synth->controlIndex(fx),0);}
 check(finite,"all nine effects render finite audio");check(allocations==0,"no C++ allocations in callback (full graph, modulation, effects)");std::cout<<"callback_allocations="<<allocations<<std::endl;
 synth->set(id("effect_slot"),1);synth->set(id("effect_type"),8);int order[9];vital::utils::decodeFloatToOrder(order,synth->get(synth->controlIndex("effect_chain_order")),9);check(order[0]==8,"FX reorder controls update engine order");
 auto saved=synth->internalSaveState();float sustain=synth->get(synth->controlIndex("env_3_sustain"));synth->set(synth->controlIndex("env_3_sustain"),.9f);check(synth->internalLoadState(saved.data(),saved.size()),"state parser accepts saved chunk");settle();check(std::abs(synth->get(synth->controlIndex("env_3_sustain"))-sustain)<1e-6,"canonical state round trip");
 auto savedAssets=synth->testAssets();check(!synth->internalLoadState(saved.data(),saved.size()-10),"truncated chunk rejected");check(synth->get(synth->controlIndex("env_3_sustain"))==sustain,"invalid chunk leaves parameters unchanged");
 check(savedAssets.count("sample")&&savedAssets["sample"].count("samples"),"default sample embedded in project state");
 for(int turn=0;turn<6;++turn){synth->testInit();if(turn%2)synth->set(synth->controlIndex("osc_2_on"),1);settle();check(synth->internalLoadState(saved.data(),saved.size()),"project restores across sound changes");settle();check(synth->testAssets()==savedAssets,"embedded tables, sample and curves restored exactly");}
 nlohmann::json invalid={{"synth_version","1.0.6"},{"settings",savedAssets}};invalid["settings"]["env_3_sustain"]=.99f;invalid["settings"]["lfos"][0]["num_points"]=101;
 bool rejected=false;try{synth->testImport(invalid);}catch(const std::exception&){rejected=true;}
 check(rejected&&synth->get(synth->controlIndex("env_3_sustain"))==sustain,"invalid preset rejected before changing sound parameters");
 auto beforeLateFailure=synth->testAssets();auto lateFailure=invalid;
 lateFailure["settings"]=beforeLateFailure;lateFailure["settings"]["sample"]["samples"]="broken";
 lateFailure["settings"]["wavetables"][0]["name"]="Prepared but must not commit";
 rejected=false;try{synth->testImport(lateFailure);}catch(...){rejected=true;}
 check(rejected&&synth->testAssets()==beforeLateFailure&&synth->get(synth->controlIndex("env_3_sustain"))==sustain,"sample failure after table preparation preserves previous sound and all assets");
 nlohmann::json ramps={{"synth_version","1.6.4"},{"settings",{{"filter_1_cutoff",63},{"modulation_1_ramp_up",-10},{"modulation_64_ramp_down",-10}}}};
 synth->testImport(ramps);check(synth->get(synth->controlIndex("filter_1_cutoff"))==63,"1.6 minimum ramp fields import with documented compatibility bypass");
 for(const auto& field:{"modulation_1_ramp_up","modulation_64_ramp_down","modulation_65_ramp_up"}){auto bad=ramps;bad["settings"][field]=-9;bool rejected=false;try{synth->testImport(bad);}catch(...){rejected=true;}check(!rejected&&synth->get(synth->controlIndex("filter_1_cutoff"))==63&&synth->testImportNotes().size()==1,"configured or unknown ramp loads and is reported as left out");}
 auto modRamp=ramps;modRamp["settings"]["modulations"]=nlohmann::json::array({{{"source","lfo_1"},{"destination","modulation_1_ramp_up"}}});rejected=false;try{synth->testImport(modRamp);}catch(...){rejected=true;}check(!rejected&&synth->testImportNotes().size()==1&&synth->testImportNotes()[0].find("Mod target skipped")==0&&synth->getInt(id("route_1_destination"))==0,"route to an unknown target is skipped and reported, not connected elsewhere");
 {nlohmann::json modern={{"synth_version","1.5.5"},{"settings",{{"filter_1_cutoff",64},{"osc_1_spectral_morph_type",14},{"osc_2_spectral_morph_type",3},{"osc_1_spectral_morph_phase",.25},{"pitch_env_type",0}}}};
  bool threw=false;try{synth->testImport(modern);}catch(...){threw=true;}
  check(!threw&&synth->get(synth->controlIndex("filter_1_cutoff"))==64,"preset with newer spectral mode and unknown setting loads");
  check(synth->getInt(synth->controlIndex("osc_1_spectral_morph_type"))==0&&synth->getInt(synth->controlIndex("osc_2_spectral_morph_type"))==3,"unavailable spectral mode is switched off, supported modes are kept");
  check(synth->testImportNotes().size()==3,"every omitted feature is reported once");
  auto broken=modern;broken["settings"]["filter_1_model"]=99;threw=false;try{synth->testImport(broken);}catch(...){threw=true;}
  check(threw&&synth->get(synth->controlIndex("filter_1_cutoff"))==64,"out-of-range engine value is still rejected before sound mutation");
  synth->testImport(ramps);check(synth->testImportNotes().empty(),"clean import clears earlier notes");}
 // Effects mixed to exactly 0 behind a macro are not processed; anything else keeps running.
 {auto settleFx=[&]{for(int i=0;i<40;++i){render();std::this_thread::sleep_for(std::chrono::milliseconds(2));}};
  nlohmann::json gated={{"synth_version","1.0.6"},{"settings",{{"reverb_on",1},{"reverb_dry_wet",0},{"delay_on",1},{"delay_dry_wet",0},{"chorus_on",1},{"chorus_dry_wet",0.3},{"macro_control_1",0},
   {"modulations",nlohmann::json::array({{{"source","macro_control_1"},{"destination","reverb_dry_wet"}},{{"source","lfo_1"},{"destination","delay_dry_wet"}}})}}}};
  synth->testImport(gated);settleFx();
  check(synth->getBool(synth->controlIndex("reverb_on"))&&!synth->testEngineSwitch("reverb_on"),"reverb at mix 0 behind a closed macro is skipped while its switch stays on");
  check(synth->testEngineSwitch("delay_on"),"effect whose mix is modulated by an LFO keeps running");
  check(synth->testEngineSwitch("chorus_on"),"effect with a non-zero mix keeps running");
  synth->set(synth->controlIndex("macro_control_1"),.4f);settleFx();
  check(synth->testEngineSwitch("reverb_on"),"opening the macro starts the effect again");
  synth->set(synth->controlIndex("macro_control_1"),0);settleFx();synth->set(synth->controlIndex("reverb_dry_wet"),.2f);settleFx();
  check(synth->testEngineSwitch("reverb_on"),"raising the mix itself starts the effect again");
  synth->set(synth->controlIndex("reverb_on"),0);settleFx();check(!synth->testEngineSwitch("reverb_on"),"switching the effect off still works");
  synth->testImport(ramps);settleFx();}
 nlohmann::json stack={{"synth_version","1.5.5"},{"settings",savedAssets}};stack["settings"]["osc_1_spectral_morph_phase"]=.5;
 for(int choice:{5,6,8,11,12}){stack["settings"]["osc_1_stack_style"]=choice;synth->testImport(stack);int expected=choice==5?11:choice>=6&&choice<=11?choice-1:choice;check(synth->get(synth->controlIndex("osc_1_stack_style"))==expected,"1.5 stack IDs translated without changing intervals");}
 stack["synth_version"]="1.0.6";stack["settings"].erase("osc_1_spectral_morph_phase");stack["settings"]["osc_1_stack_style"]=8;synth->testImport(stack);check(synth->get(synth->controlIndex("osc_1_stack_style"))==8,"1.0 stack IDs preserved");
 auto captureTable=[&](bool square){
  LineGenerator line;if(square)line.initSquare();else line.initSin();vital::Wavetable table(257);WavetableCreator creator(&table);creator.jsonToState(line.stateToJson());
  nlohmann::json sound={{"synth_version","1.0.6"},{"settings",savedAssets}};sound["settings"]["wavetables"][0]=creator.stateToJson();sound["settings"]["osc_1_random_phase"]=0;sound["settings"]["env_1_attack"]=0;sound["settings"]["env_1_sustain"]=1;sound["settings"]["polyphony"]=1;
  synth->testImport(sound);synth->reset();auto note=mpc::MidiEvent::noteOn(0,60,100);ctx.midi=&note;ctx.numMidiEvents=1;render();ctx.numMidiEvents=0;
  for(int i=0;i<40;++i)render();std::vector<float> capture;for(int i=0;i<8;++i){render();capture.insert(capture.end(),left,left+ctx.numFrames);}ctx.midi=notes.data();return capture;
 };
 auto sine=captureTable(false),square=captureTable(true),sineAgain=captureTable(false);double changed=0,restored=0;
 for(size_t i=0;i<sine.size();++i){changed+=std::abs(sine[i]-square[i]);restored+=std::abs(sine[i]-sineAgain[i]);}
 check(changed/sine.size()>.005&&restored/sine.size()<1e-5,"same-frame-count wavetable replacement changes audio and restores exactly");
 std::cout<<"wavetable_changed_mean="<<changed/sine.size()<<" restored_mean="<<restored/sine.size()<<std::endl;
 if(argc>1&&argv[1][0]){int accepted=0,rejected=0;for(const auto& e:std::filesystem::recursive_directory_iterator(argv[1]))if(e.path().extension()==".vital"){
   try{std::ifstream in(e.path());nlohmann::json preset;in>>preset;synth->testImport(preset);++accepted;ctx.numMidiEvents=8;render();ctx.numMidiEvents=0;for(int b=0;b<8;++b)render();std::cout<<"IMPORTED "<<e.path().string()<<std::endl;}
   catch(const std::exception& ex){++rejected;std::cout<<"REJECTED "<<e.path().string()<<" : "<<ex.what()<<std::endl;}}
   std::cout<<"presets_imported="<<accepted<<" presets_rejected="<<rejected<<std::endl;check(accepted>0,"real local presets imported");}
 check(finite,"finite audio after imported presets");
 if(argc>3){
  int selector=id("preset_select");auto chooseFile=[&](const std::string& name){for(int n=1;n<=int(synth->param(selector).max);++n){std::string label;synth->formatValue(selector,float(n),label);if(label==name){synth->set(selector,float(n));synth->set(id("library_load"),synth->getBool(id("library_load"))?0:1);settle();return true;}}return false;};
  auto tap=[&](const std::string& name){int p=id(name);synth->set(p,synth->getBool(p)?0:1);};
  synth->testInit();settle();
  check(synth->getBool(Vitaleon::FullMode)&&synth->displayText(id("library_loaded_0"))=="Init","Init sound uses the single full engine");
  synth->setNormalised(id("home_1"),.5f);synth->setNormalised(id("home_5"),1);
  check(std::abs(synth->getNormalised(synth->controlIndex("filter_1_cutoff"))-.5f)<1e-5&&synth->getInt(synth->controlIndex("osc_1_unison_voices"))==16,"overview controls always use full-engine parameters and ranges");
  tap("library_row_0");
  check(!synth->busy()&&synth->getBool(Vitaleon::FullMode),"touch browsing does not stop audio or switch engine");
  check(synth->displayText(id("library_selected_0"))=="01 Import Test","touch row selects actual indexed filename");
  check(chooseFile("03 Unsupported")&&synth->getBool(Vitaleon::FullMode),"unsupported preset preserves current engine");
  check(chooseFile("01 Import Test")&&synth->get(synth->controlIndex("filter_1_cutoff"))==60,"Content folder preset loads through worker");
  check(synth->testFocusedFile()==synth->testLoadedFile(),"LIBRARY LOAD focuses the successfully loaded browser row");
  check(synth->getBool(Vitaleon::FullMode),"valid import remains on the single engine");
  check(synth->displayText(id("library_loaded_0"))=="01 Import Test","loaded label identifies actual successful import");
  check(chooseFile("02 Bank Test")&&synth->get(synth->controlIndex("filter_1_cutoff"))==77,"compressed bank preset loads through worker");
  check(chooseFile("03 Unsupported")&&synth->get(synth->controlIndex("filter_1_cutoff"))==77&&synth->getInt(id("load_status"))==2,"unsupported file preserves previous sound controls and reports error");
  check(synth->displayText(id("library_loaded_0"))=="02 Bank Test","failed load retains previous loaded-name label");
  std::string message;for(int i=0;i<4;++i){auto part=synth->displayText(id("display_load_text_"+std::to_string(i)));check(part.size()<=31,"status segment fits MPC host string limit");message+=part;}
  check(message==synth->displayText(id("load_status"))&&message.find("filter_1_model")!=std::string::npos,"MPC status segments retain full unsupported-feature reason");
  tap("library_load");settle();check(synth->getInt(id("load_status"))==2,"same failed preset can be retried without changing selection");
  tap("library_next");check(synth->getInt(id("library_page"))==1&&!synth->busy(),"touch page navigation is read-only");
  /* Release makes no write with persistent command bits. */ check(synth->getInt(id("library_page"))==1,"button release needs no second parameter write");
  tap("library_bank_next");check(synth->getInt(id("library_page"))==0&&synth->displayText(id("library_bank_text_0"))=="Imported Bank","bank navigation resets list to first page");
  tap("library_row_0");check(synth->displayText(id("library_selected_0"))=="02 Bank Test","filtered bank row maps to correct preset");
  tap("library_load");settle();check(synth->get(synth->controlIndex("filter_1_cutoff"))==77,"LOAD applies preset selected by touch row");
  synth->set(synth->controlIndex("filter_1_cutoff"),23);tap("library_load");settle();check(synth->get(synth->controlIndex("filter_1_cutoff"))==77,"LOAD reloads same preset after edits");
  auto beforeBlank=synth->getInt(selector);tap("library_row_5");check(synth->getInt(selector)==beforeBlank,"empty row cannot select or load another sound");
  if(argc>2){nlohmann::json values=nlohmann::json::array();for(int i=0;i<synth->numParams();++i)values.push_back({{"id",synth->param(i).id},{"name",synth->testDeclaredName(i)},{"index",i},{"value",synth->getNormalised(i)},{"display",synth->displayText(i)}});std::ofstream file(std::string(argv[2])+"-library.json");file<<values.dump(2);}
  auto loadedState=synth->internalSaveState();synth->testInit();settle();check(synth->internalLoadState(loadedState.data(),loadedState.size()),"imported state accepted");settle();  check(synth->displayText(id("library_loaded_0"))=="02 Bank Test"&&synth->get(synth->controlIndex("filter_1_cutoff"))==77,"loaded filename and sound survive project restore");
  // Random preset (0.3.35): the deck deals every installed sound once per cycle, so a
  // bank of N cannot repeat a preset until the other N-1 have played.
  synth->testSeedRandom(7);
  const int randomButton=id("library_random"),installed=int(synth->param(selector).max);
  auto pressRandom=[&]{synth->set(randomButton,1);settle();synth->set(randomButton,0);settle();};
  std::vector<int> dealt;bool randomFocusFollowsLoad=true;
  for(int n=0;n<installed;++n){
   pressRandom();const int file=synth->getInt(selector);dealt.push_back(file);
   int framed=0,focusedRow=-1;bool soundRow=false;
   for(int row=0;row<6;++row)if(synth->getNormalised(id("library_favourite_row_state_"+std::to_string(row)))>.9f){++framed;focusedRow=row;}
   if(focusedRow>=0)soundRow=synth->getNormalised(id("storage_available_"+std::to_string(focusedRow)))>.9f;
   const int focusFile=synth->testFocusedFile(),loadedFile=synth->testLoadedFile();
   const int status=synth->getInt(id("load_status"));
   if(focusFile!=loadedFile||framed!=1||!soundRow||(status==2?loadedFile==file:loadedFile!=file))std::cout<<"RANDOM_FOCUS_DETAIL request="<<file<<" loaded="<<loadedFile<<" focus="<<focusFile<<" status="<<status<<" framed="<<framed<<" row="<<focusedRow<<" sound="<<soundRow<<std::endl;
   randomFocusFollowsLoad&=focusFile==loadedFile&&framed==1&&soundRow&&(status==2?loadedFile!=file:loadedFile==file);
  }
  int duplicates=0,smallest=installed+1;
  for(size_t a=0;a<dealt.size();++a){smallest=std::min(smallest,dealt[a]);for(size_t b=a+1;b<dealt.size();++b)if(dealt[a]==dealt[b])++duplicates;}
  check(installed>2&&int(dealt.size())==installed&&!duplicates&&smallest>0&&!synth->busy(),"random preset deals every installed sound once per cycle");
  check(randomFocusFollowsLoad,"the library reveals and frames the exact sound loaded by every dice press");
  // The header above the plugin prints the host's current program. The dice loads
  // straight from the index, so the load must also move that program slot to the
  // sound it dealt (this fixture has no built-in programs, so the map is 1:1).
  check(synth->currentProgram()==synth->getInt(selector)-1,"the dice points the host's program at the sound it loaded");
  const int lastDealt=dealt.back();std::vector<int> again;
  for(int n=0;n<2;++n){pressRandom();again.push_back(synth->getInt(selector));}
  check(again[0]!=lastDealt&&again[1]!=again[0],"random preset never repeats across the cycle boundary");
  // Tap feedback: the dice shows the pressed frame while the tap loads, then the
  // service loop turns it off. The command handle must stay free for the next tap.
  const int flashIndex=id("library_random_flash");
  synth->set(randomButton,1);
  check(std::abs(synth->getNormalised(flashIndex)-.5f)<1e-5,"a dice tap lights the button while the preset loads");
  settle();
  check(std::abs(synth->getNormalised(flashIndex)-.5f)<1e-5,"the dice stays lit after the load so the host's first repaint shows it");
  std::this_thread::sleep_for(std::chrono::milliseconds(600));
  synth->set(randomButton,0);
  check(synth->getNormalised(flashIndex)<1e-5,"the dice button goes dark again after the flash");
  // Random preset via MIDI (0.3.36): LEARN takes the next note, that note then deals
  // the next card, and the assignment travels with the project chunk.
  const int learnButton=id("library_random_learn"),noteParam=id("library_random_note");
  mpc::MidiEvent single{};ctx.midi=&single;ctx.numMidiEvents=1;
  auto playNote=[&](int note,bool on){single=on?mpc::MidiEvent::noteOn(0,note,100):mpc::MidiEvent::noteOff(0,note);ctx.midi=&single;ctx.numMidiEvents=1;render();ctx.numMidiEvents=0;settle();std::this_thread::sleep_for(std::chrono::milliseconds(30));settle();};
  synth->set(learnButton,1);settle();
  check(synth->getInt(noteParam)==-1&&synth->displayText(noteParam)=="MIDI learn: play a note","LEARN waits for the next MIDI note");
  playNote(99,true);
  check(synth->getInt(noteParam)==99&&synth->displayText(noteParam)=="MIDI 99","LEARN takes the note that was played");
  const int beforeTrigger=synth->getInt(selector);playNote(99,true);playNote(99,false);
  check(synth->getInt(selector)!=beforeTrigger,"the learned MIDI note deals a random preset");
  const int afterTrigger=synth->getInt(selector);playNote(98,true);playNote(98,false);
  check(synth->getInt(selector)==afterTrigger,"other MIDI notes still play instead of dealing");
  auto midiState=synth->internalSaveState();synth->testInit();settle();
  check(synth->internalLoadState(midiState.data(),midiState.size()),"state with a learned MIDI note accepted");settle();
  check(synth->getInt(noteParam)==99&&synth->displayText(noteParam)=="MIDI 99","the learned MIDI note survives a project round trip");
  synth->set(learnButton,1);settle();synth->set(learnButton,1);settle();
  check(synth->getInt(noteParam)==-1&&synth->displayText(noteParam)=="MIDI off","a second LEARN tap leaves the MIDI trigger off");
  // User report (0.3.36): the learned note left a sustained voice, because the note
  // played to learn it was recorded as held before it existed and its note-off then
  // counted as a trigger. Nothing may stay in held_ for the learned note.
  synth->set(learnButton,1);settle();playNote(60,true);playNote(60,false);
  check(synth->getInt(noteParam)==60,"LEARN can be re-armed for another note");
  check(synth->testHeld(0,60)==0,"the learned note leaves nothing held, so no voice can hang");
  playNote(60,true);
  check(synth->testHeld(0,60)==0,"the trigger note is never recorded as a held key");
  playNote(60,false);
  playNote(50,true);
  check(synth->testHeld(0,50)>0,"any other note is still recorded as a held key");
  playNote(50,false);
  synth->set(learnButton,1);settle();synth->set(learnButton,1);settle();
  check(synth->getInt(noteParam)==-1,"the checks leave no learned MIDI note behind");
  // Favourites (0.3.37): the heart of a LIST row stores the preset's relative label in
  // Favourites.json, the file is read again on start, and the learned note toggles the
  // loaded sound without leaving a held key behind.
  {
   const int row0=id("library_favourite_row_0"),row5=id("library_favourite_row_5");
   const int favNote=id("library_favourite_note"),favLearn=id("library_favourite_learn");
   const std::string favouritesFile=synth->testFavouritesPath();
   // The heart look is the row's state readout, not the tap handle (which returns to 0).
   // 0 = no heart (drive, folder, bank, empty row), 0.5 = a sound without a heart, 1 = favourite.
   auto heartState=[&](int row){return synth->getNormalised(id("library_favourite_state_"+std::to_string(row)));};
   auto heart=[&](int row){return heartState(row)>0.75f;};
   auto favouritesText=[&]{std::vector<uint8_t> bytes;if(!mpc::readFile(favouritesFile,bytes))return std::string();return std::string(bytes.begin(),bytes.end());};
   // The LIBRARY rows are the drive browser, so a heart belongs to the entry a row shows
   // (user report: the hearts kept the state of the first list while navigating).
   auto browserRow=[&](const std::string& text){for(int p=0;p<10;++p){for(int row=0;row<6;++row)if(synth->displayText(id("storage_row_"+std::to_string(row*2+1)))==text){synth->set(id("storage_command_"+std::to_string(6+row)),1);settle();return true;}synth->set(id("storage_command_4"),1);settle();}return false;};
   // 0.3.45 (user request): the browser opens in the plugin's Presets folder, and UP
   // climbs to Content without a detour over the drive list.
   {const std::string place=synth->displayText(id("storage_path_0"));
    check(place.size()>=15&&place.compare(place.size()-15,15,"Content/Presets")==0,"the library browser starts in Content/Presets");}
   synth->set(id("storage_command_1"),1);settle();
   {const std::string place=synth->displayText(id("storage_path_0"));
    check(place.size()>=7&&place.compare(place.size()-7,7,"Content")==0,"UP from the start folder reaches Content");}
   synth->set(id("storage_command_0"),1);settle();
   check(heartState(0)==0.f,"a drive row carries no heart");
   check(browserRow("Plugin Content")&&browserRow("Presets"),"the drive browser reaches the installed presets");
   std::remove(favouritesFile.c_str());synth->testReloadFavourites();settle();
   check(std::abs(heartState(0)-.5f)<1e-6&&heart(0)==0&&heart(5)==0,"a missing favourites file leaves every preset unhearted");
   synth->set(row0,1);settle();
   check(heart(0)==1&&favouritesText().find("\"favourites\":[\"")!=std::string::npos,"a heart tap stores the preset in Favourites.json");
   synth->testReloadFavourites();settle();
   check(heart(0)==1,"the heart survives reading the file again");
   synth->set(id("storage_command_4"),1);settle();
   check(std::abs(heartState(0)-.5f)<1e-6&&heartState(5)==0.f,"the hearts follow the rows of the next page and an empty row carries none");
   synth->set(row5,1);settle();
   check(heart(5)==0&&favouritesText().find("01 Import Test.vital")!=std::string::npos,"an empty row cannot be favourited");
   synth->set(id("storage_command_3"),1);settle();
   check(heart(0)==1,"the favourited preset keeps its heart on its own row");
   // Favourites-only view (0.3.38): the LIST shows hearted presets only and follows them.
   const int favsOnly=id("library_favourites_only");
   synth->set(favsOnly,1);settle();
   check(synth->getBool(favsOnly)==1&&synth->displayText(id("library_page_text"))=="1 favourites","the favourites view counts only hearted presets");
   check(synth->displayText(id("library_name_0"))!="No favourites yet","the hearted preset is the first row of the favourites view");
   synth->set(row0,1);settle();
   check(synth->displayText(id("library_name_0"))=="No favourites yet","removing the last heart empties the favourites view");
   synth->set(favsOnly,0);settle();
   check(synth->displayText(id("library_page_text"))!=std::string("0 favourites")&&synth->displayText(id("library_name_0"))!="No favourites yet","switching the view off lists the bank again");
   synth->set(row0,1);settle();
   // Learned note: it works on the sound that is loaded, and the key never becomes a voice.
   synth->set(id("library_row_0"),1);settle();synth->set(id("library_load"),1);settle();
   synth->set(favLearn,1);settle();
   check(synth->getInt(favNote)==-1&&synth->displayText(favNote)=="Fav learn: play a note","FAV waits for the next MIDI note");
   playNote(64,true);
   check(synth->getInt(favNote)==64&&synth->displayText(favNote)=="Fav 64","FAV takes the note that was played");
   check(synth->testHeld(0,64)==0,"the favourite key leaves nothing held");
   playNote(64,true);playNote(64,false);
   check(heart(0)==0,"the learned note removes the favourite of the loaded sound");
   playNote(64,true);playNote(64,false);
   check(heart(0)==1,"the learned note sets it again");
   check(synth->getNormalised(id("library_loaded_favourite"))>0.5f,"the message badge shows the loaded preset as a favourite");
   // Regression: playing notes must not disturb the hearts (user report: the markers
   // vanished as soon as a MIDI note was played).
   playNote(50,true);playNote(50,false);
   check(heart(0)==1,"a played note leaves the hearts alone");
   synth->set(row0,1);settle();
   check(heart(0)==0&&favouritesText().find("\"favourites\":[]")!=std::string::npos,"a second heart tap removes the favourite from the file");
   check(synth->getNormalised(id("library_loaded_favourite"))<0.5f,"the message badge clears when the loaded preset loses its heart");
   synth->set(row0,1);settle();
   {std::ofstream broken(favouritesFile,std::ios::binary);broken<<"{not json";}
   synth->testReloadFavourites();settle();
   check(heart(0)==0,"a broken favourites file reads as an empty list");
   synth->set(favLearn,1);settle();synth->set(favLearn,1);settle();
   check(synth->getInt(favNote)==-1&&synth->displayText(favNote)=="Fav off","a second FAV tap leaves the favourite note off");
   std::remove(favouritesFile.c_str());synth->testReloadFavourites();settle();
   check(heart(0)==0,"the checks leave no favourites behind");
  }
  // Learned MIDI keys as settings (user report): both LEARN assignments live in
  // MidiLearn.json, so a new instance starts with the same remote controls instead of
  // MIDI off, and a project restore cannot switch them off either.
  {
   const int favNote=id("library_favourite_note"),randNote=id("library_random_note");
   const int favLearn=id("library_favourite_learn"),randLearn=id("library_random_learn");
   const std::string learnFile=synth->testMidiLearnPath();
   auto learnText=[&]{std::vector<uint8_t> bytes;if(!mpc::readFile(learnFile,bytes))return std::string();return std::string(bytes.begin(),bytes.end());};
   std::remove(learnFile.c_str());synth->testReloadMidiLearn();settle();
   check(synth->getInt(favNote)==-1&&synth->getInt(randNote)==-1,"a missing learn file starts with both keys off");
   synth->set(favLearn,1);settle();playNote(73,true);settle();
   synth->set(randLearn,1);settle();playNote(74,true);settle();
   check(synth->getInt(favNote)==73&&synth->getInt(randNote)==74,"both keys take the notes that were played");
   check(learnText().find("\"random_note\":74")!=std::string::npos&&learnText().find("\"favourite_note\":73")!=std::string::npos,"both learned keys are stored in MidiLearn.json");
   synth->testReloadMidiLearn();settle();
   check(synth->getInt(favNote)==73&&synth->getInt(randNote)==74,"a new instance starts with both learned keys");
   // A chunk saved with MIDI off must not win over the file the instance read.
   synth->testInit();settle();
   auto cleared=synth->internalSaveState();
   check(synth->internalLoadState(cleared.data(),cleared.size()),"state without learned keys accepted");settle();
   check(synth->getInt(favNote)==73&&synth->getInt(randNote)==74,"a restored project keeps the keys the file holds");
   // Turning a key off is a setting too: the next instance keeps it off.
   synth->set(randLearn,1);settle();synth->set(randLearn,1);settle();
   check(synth->getInt(randNote)==-1,"a second LEARN tap leaves the key off");
   synth->testReloadMidiLearn();settle();
   check(synth->getInt(randNote)==-1&&synth->getInt(favNote)==73,"the off state is a setting the next instance reads");
   std::remove(learnFile.c_str());synth->testReloadMidiLearn();settle();
   check(synth->getInt(favNote)==-1&&synth->getInt(randNote)==-1,"the checks leave no learned keys behind");
  }
  // Favourites list (0.3.39, user request): the FAVS view works like the wavetable picker.
  // The wheel moves a cursor, the page follows it, the row frame marks it, the rows name
  // the favourites (not the drive browser) and a row tap loads the sound it shows.
  {
   const int favsOnly=id("library_favourites_only"),favStep=id("library_favourite_step"),page=id("library_page");
   std::remove(synth->testFavouritesPath().c_str());synth->testReloadFavourites();settle();
   // Seven hearts in the drive browser, spread over both pages of the preset folder: a
   // heart belongs to the row that is on screen, so it is set through the browser rows.
   auto browserRow=[&](const std::string& text){for(int p=0;p<10;++p){for(int row=0;row<6;++row)if(synth->displayText(id("storage_row_"+std::to_string(row*2+1)))==text){synth->set(id("storage_command_"+std::to_string(6+row)),1);settle();return true;}synth->set(id("storage_command_4"),1);settle();}return false;};
   synth->set(id("storage_command_0"),1);settle();
   check(browserRow("Plugin Content")&&browserRow("Presets"),"the drive browser reaches the installed presets again");
   for(int at=0;at<7;++at){if(at==6){synth->set(id("storage_command_4"),1);settle();}synth->set(id("library_favourite_row_"+std::to_string(at%6)),1);settle();}
   synth->set(favsOnly,1);settle();
   check(synth->getInt(page)==0&&synth->displayText(id("library_page_text"))=="7 favourites","the favourites view starts on its first page and counts seven");
   check(synth->displayText(id("storage_row_0"))==">"&&synth->displayText(id("storage_row_2"))=="FAV","the FAVS rows are the favourites list, marked at the cursor");
   const std::string first=synth->displayText(id("library_name_0")),head=first.substr(0,std::min<size_t>(10,first.size()));
   check(!head.empty()&&synth->displayText(id("storage_row_1")).compare(0,head.size(),head)==0,"the FAVS row shows the favourite's name");
   synth->set(favStep,6);settle();
   check(synth->getInt(page)==1,"the page follows the favourite cursor");
   check(synth->getNormalised(id("library_favourite_row_state_0"))>0.9f&&synth->getNormalised(id("library_favourite_row_state_1"))<0.75f,"the row frame marks only the cursor row");
   check(synth->displayText(favStep)=="7/7","the wheel shows the position in the favourites list");
   const std::string seventh=synth->displayText(id("library_name_0"));
   synth->set(id("storage_command_6"),1);settle();
   check(!seventh.empty()&&synth->displayText(id("library_selected_0"))==seventh&&synth->testFocusedFile()==synth->testLoadedFile(),"a row tap loads and focuses the favourite the cursor shows");
   synth->set(id("library_favourite_row_0"),1);settle();
   check(synth->displayText(id("library_page_text"))=="6 favourites"&&synth->getInt(page)==0,"removing the last heart of a page follows the shorter list");
   synth->set(favsOnly,0);settle();
   std::remove(synth->testFavouritesPath().c_str());synth->testReloadFavourites();settle();
   // Back to the drive list before the wheel returns to 0: the wheel resting on a preset
   // row would load that sound and change the state the following checks examine.
   synth->set(id("storage_command_0"),1);settle();synth->set(favStep,0);settle();
  }
  ctx.midi=notes.data();ctx.numMidiEvents=0;
 }
 if(argc>4){
  nlohmann::json skin;std::ifstream input(argv[4]);input>>skin;
  bool browserCommands=false;
  for(const auto& tab:skin["pageData"]["tabs"])
   for(const auto& entry:tab["componentDefinition"]["componentsData"]){
    std::string name=entry["componentData"]["name"];
    browserCommands|=name=="SELECT"||name=="LOAD";
   }
  check(!browserCommands,"failed custom SELECT/LOAD browser is absent from the shipped skin");
  check(skinHasComponent(skin,"Random preset"),"the shipped skin carries the LIBRARY page's random preset button");
  check(skinHasComponent(skin,"Favourite row 1")&&skinHasComponent(skin,"Favourite row 6"),"the shipped skin carries a heart on every LIBRARY row");
  check(skinHasComponent(skin,"Library row 1")&&skinHasComponent(skin,"Library row 6"),"every LIBRARY row is one focus stop for the data wheel");
  check(!skinHasComponent(skin,"Page cursor"),"the LIBRARY list needs no separate wheel tile");
  check(skinHasComponent(skin,"Favourite row frame 1")&&skinHasComponent(skin,"Favourite row frame 6"),"the shipped skin carries a frame on every LIBRARY row");
  check(skinHasComponent(skin,"FAV")&&skinHasComponent(skin,"Favourite MIDI"),"the shipped skin carries the favourite learn button and its label");
 }
 // Verify audible filter action, rather than checking only the displayed value.
 // Both HOME and FILTER 1 use the same parameter handles.
 {
  synth->testInit();settle();
  synth->set(id("home_filter_on"),1);
  synth->set(synth->controlIndex("osc_1_wave_frame"),170);synth->set(synth->controlIndex("env_1_sustain"),1);
  auto energy=[&](float cutoff,bool enabled){
   synth->set(id("home_filter_on"),enabled?1:0);synth->setNormalised(id("home_1"),cutoff);
   synth->reset();auto note=mpc::MidiEvent::noteOn(0,60,100);ctx.midi=&note;ctx.numMidiEvents=1;render();ctx.numMidiEvents=0;
   for(int b=0;b<150;++b)render();double e=0;for(int b=0;b<60;++b){render();for(int n=0;n<ctx.numFrames;++n)e+=left[n]*left[n]+right[n]*right[n];}
   ctx.midi=notes.data();return e;
  };
  double low=energy(.08f,true),high=energy(.9f,true),bypass=energy(.08f,false);
  std::cout<<"filter_audio_program=Init low="<<low<<" high="<<high<<" bypass="<<bypass<<std::endl;
  check(high>low*4&&high>1e-8&&bypass>low*4,"Init HOME/FILTER 1 cutoff changes rendered audio; bypass is explicit");
 }
 // 0.4.1 (user report): a mapped matrix route has to be audible. Measured on the
 // rendered audio, because the host shows the mapping either way.
 {
  auto energy=[&](int blocks){double e=0;for(int b=0;b<blocks;++b){render();for(int n=0;n<ctx.numFrames;++n)e+=left[n]*left[n]+right[n]*right[n];}return e/std::max(1,blocks*ctx.numFrames);};
  auto start=[&]{synth->testInit();settle();
   synth->set(id("home_filter_on"),1);synth->setNormalised(id("home_1"),.12f);
   synth->set(synth->controlIndex("osc_1_wave_frame"),170);synth->set(synth->controlIndex("env_1_sustain"),1);};
  auto play=[&]{synth->reset();auto note=mpc::MidiEvent::noteOn(0,60,100);ctx.midi=&note;ctx.numMidiEvents=1;render();ctx.numMidiEvents=0;ctx.midi=nullptr;};
  auto wheel=[&](int value){auto cc=mpc::MidiEvent::cc(0,1,value);ctx.midi=&cc;ctx.numMidiEvents=1;render();ctx.numMidiEvents=0;ctx.midi=nullptr;};
  auto route=[&](const char* source){
   synth->set(id("route_1_source"),choice(id("route_1_source"),source));
   synth->set(id("route_1_destination"),choice(id("route_1_destination"),"filter_1_cutoff"));
   synth->set(byName("modulation 1 amount"),1.0f);settle();};
  start();play();wheel(0);double quiet=energy(40);wheel(127);play();double loud=energy(40);
  std::cout<<"matrix_no_route quiet="<<quiet<<" loud="<<loud<<std::endl;
  check(loud<quiet*2.0,"an unmapped mod wheel changes nothing");
  start();route("mod_wheel");wheel(0);play();double closed=energy(40);wheel(127);play();double opened=energy(40);
  std::cout<<"matrix_modwheel closed="<<closed<<" opened="<<opened<<std::endl;
  check(opened>closed*2.0&&opened>1e-6,"MOD MATRIX: mod wheel on filter 1 cutoff opens the filter");
  // The touchscreen's own path: the TARGET cell writes the route parameter by
  // plain index (77 = filter_1_cutoff in the picker's order) and the AMOUNT
  // fader writes UI Control 1 of the visible MATRIX section.
  start();int target=id("route_1_destination");synth->set(target,77);
  synth->set(id("route_1_source"),choice(id("route_1_source"),"mod_wheel"));
  synth->set(id("ui_group"),6);synth->set(id("ui_page"),34);synth->set(id("ui_section"),0);
  synth->setNormalised(id("ui_knob_0"),1.0f);settle();
  std::cout<<"matrix_picker target='"<<synth->displayText(target)<<"' source='"<<synth->displayText(id("route_1_source"))<<"' amount='"<<synth->displayText(byName("modulation 1 amount"))<<"'"<<std::endl;
  check(synth->displayText(target)=="filter 1 cutoff"&&synth->displayText(id("route_1_source"))=="mod wheel","the TARGET picker index reaches the route and the cells spell the route out");
  wheel(0);play();double picked=energy(40);wheel(127);play();double pickedOpen=energy(40);
  std::cout<<"matrix_picked_route closed="<<picked<<" opened="<<pickedOpen<<std::endl;
  check(pickedOpen>picked*2.0&&pickedOpen>1e-6,"MOD MATRIX: the AMOUNT fader and the TARGET picker drive the route");
  // A project save/load restores every parameter; the route has to sound afterwards.
  std::vector<float> snapshot;for(int i=0;i<synth->numParams();++i)snapshot.push_back(synth->getNormalised(i));
  synth->set(id("route_1_source"),0.0f);synth->set(id("route_1_destination"),0.0f);settle();
  for(int i=0;i<synth->numParams();++i)if(synth->getNormalised(i)!=snapshot[size_t(i)])synth->setNormalised(i,snapshot[size_t(i)]);
  settle();
  wheel(0);play();double restored=energy(40);wheel(127);play();double restoredOpen=energy(40);
  std::cout<<"matrix_restored closed="<<restored<<" opened="<<restoredOpen<<std::endl;
  check(restoredOpen>restored*2.0&&restoredOpen>1e-6,"MOD MATRIX: a restored parameter set still connects the route");
  start();route("lfo_1");play();double low=1e9,high=0;
  for(int b=0;b<120;++b){double e=energy(6);low=std::min(low,e);high=std::max(high,e);}
  std::cout<<"matrix_lfo low="<<low<<" high="<<high<<std::endl;
  check(high>low*1.5,"MOD MATRIX: an LFO route reaches the same target");
  ctx.midi=nullptr;ctx.numMidiEvents=0;
 }
 // Exercise the exported entry point and real VST dispatcher used by the
 // host's PRESET dropdown, independently of the retired custom browser.
 if(argc>3){
  AEffect* effect=VSTPluginMain(displayHost);
  auto* native=static_cast<Vitaleon*>(effect->object);
  auto dispatch=[&](int opcode,int index=0,VstIntPtr value=0,void* ptr=nullptr,float opt=0){return effect->dispatcher(effect,opcode,index,value,ptr,opt);};
  dispatch(effOpen);dispatch(effSetSampleRate,0,0,nullptr,44100);dispatch(effSetBlockSize,0,512);dispatch(effMainsChanged,0,1);
  auto waitNative=[&]{for(int i=0;i<10000&&native->busy();++i){effect->processReplacing(effect,nullptr,outputs,128);std::this_thread::sleep_for(std::chrono::milliseconds(1));}check(!native->busy(),"native program service settled");};
  int loose=-1,bank=-1,secondBank=-1,unsupported=-1;std::set<std::string> names;bool validNames=true;
  for(int p=0;p<effect->numPrograms;++p){char name[256]{};validNames&=dispatch(effGetProgramNameIndexed,p,0,name)==1;std::string text=name;validNames&=!text.empty()&&text.size()<=24&&names.insert(text).second;nlohmann::json utf8=text;try{utf8.dump();}catch(...){validNames=false;}if(text=="01 Import Test")loose=p;if(text=="02 Bank Test")bank=p;if(text=="03 Unsupported")unsupported=p;if(text=="02 Bank Test #2")secondBank=p;}
  check(effect->numPrograms==11&&loose==0&&bank>0&&secondBank>0&&unsupported>0,"VST entry point exposes exactly the eleven sounds from two banks and loose files, no built-in programs");
  check(validNames&&dispatch(effGetProgram)==0,"native program enumeration has unique valid names and keeps the first sound current");
  auto select=[&](int p){dispatch(effSetProgram,0,p);waitNative();};
  int cutoff=native->controlIndex("filter_1_cutoff");
  {waitNative();char started[256]{};dispatch(effGetProgramName,0,0,started);
   check(native->get(cutoff)==60&&dispatch(effGetProgram)==0&&std::string(started)=="01 Import Test"&&native->displayText(id("library_loaded_0"))=="01 Import Test","a new instance starts with the first installed sound loaded");
   check(native->displayText(id("library_page_text"))=="11 installed sounds","library names the number of installed sounds");}
  select(bank);char current[256]{};dispatch(effGetProgramName,0,0,current);
  check(native->get(cutoff)==77&&dispatch(effGetProgram)==bank&&std::string(current)=="02 Bank Test","native PRESET selection loads compressed bank and reports current program");
  select(secondBank);check(native->get(cutoff)==88&&native->displayText(id("library_bank_text_0"))=="Second Bank","second bank with duplicate sound name selects correct archive");
  select(bank);check(native->get(cutoff)==77&&native->displayText(id("library_bank_text_0"))=="Imported Bank","switching back restores first bank without stale sound data");
  auto bankAssets=native->testAssets();
  native->set(cutoff,23);select(bank);check(native->get(cutoff)==77,"native selection reloads same bank sound after edits");
  select(loose);check(native->get(cutoff)==60,"native PRESET selection loads loose Vital file");
  select(unsupported);check(native->get(cutoff)==60&&native->displayText(id("library_loaded_0"))=="01 Import Test"&&native->getInt(id("load_status"))==2,"unsupported native program preserves last successful sound and reports failure");
  dispatch(effSetProgram,0,bank);dispatch(effSetProgram,0,loose);dispatch(effSetProgram,0,bank);waitNative();check(native->get(cutoff)==77,"rapid native program changes load the final selection");
  native->set(cutoff,42);bankAssets=native->testAssets();void* chunk=nullptr;auto bytes=dispatch(effGetChunk,0,0,&chunk);std::vector<uint8_t> edited(static_cast<uint8_t*>(chunk),static_cast<uint8_t*>(chunk)+bytes);
  dispatch(effSetProgram,0,loose);dispatch(effSetChunk,0,edited.size(),edited.data());waitNative();
  if(std::abs(native->get(cutoff)-42)>=1e-4||native->testAssets()!=bankAssets||native->displayText(id("library_loaded_0"))!="02 Bank Test")std::cout<<"RESTORE DETAIL cutoff="<<native->get(cutoff)<<" name="<<native->displayText(id("library_loaded_0"))<<" status="<<native->displayText(id("load_status"))<<" diff="<<nlohmann::json::diff(bankAssets,native->testAssets()).dump()<<std::endl;
  check(std::abs(native->get(cutoff)-42)<1e-4&&native->testAssets()==bankAssets&&native->displayText(id("library_loaded_0"))=="02 Bank Test","project chunk overrides pending native selection and restores edited bank sound");
  native->testInit();waitNative();check(native->get(cutoff)!=42&&native->displayText(id("library_loaded_0"))=="Init","Init replaces imported sound");select(bank);check(native->get(cutoff)==77,"native bank loads again after Init");
  bool audioFinite=true;for(int i=0;i<40;++i){effect->processReplacing(effect,nullptr,outputs,128);for(int n=0;n<128;++n)audioFinite&=std::isfinite(left[n])&&std::isfinite(right[n]);}check(audioFinite,"native VST processReplacing stays finite across program changes");
  check(displayUpdates.load()>0&&!displayOnAudio.load(),"host display invalidation is reentrant and stays off the audio callback");
  // Drive the real browser command parameters and actual exported program table.
  auto command=[&](int n){int p=id("storage_command_"+std::to_string(n));effect->setParameter(effect,p,native->getNormalised(p)>.5f?0:1);waitNative();};
  auto openItem=[&](const std::string& text){
    // An opened bank is shown like a folder (0.3.19): leave it before looking for the next item.
    {auto place=native->displayText(id("storage_path_0"));auto ends=[&](const char* tail){std::string t=tail;return place.size()>=t.size()&&place.compare(place.size()-t.size(),t.size(),t)==0;};
     if(ends(".vitalbank")||ends(".zip"))command(1);}
    for(int page=0;page<10;++page){for(int row=0;row<6;++row){auto name=native->displayText(id("storage_row_"+std::to_string(row*2)))+native->displayText(id("storage_row_"+std::to_string(row*2+1)));if(name.find(text)!=std::string::npos){command(6+row);return true;}}command(4);}return false;
  };
  command(0);check(openItem("Plugin Content")&&openItem("Storage Tests"),"storage browser navigates drive and directory through UI command parameters");
  float unchanged=native->get(cutoff);
  check(openItem("A small"),"browser opens external bank outside Content/Banks");
  check(native->get(cutoff)==unchanged&&effect->numPrograms>=1&&effect->numPrograms<=2,"bank indexing publishes names without changing sounding parameters");
  char externalName[256]{};dispatch(effGetProgramNameIndexed,0,0,externalName);
  check(std::string(externalName)=="Same name","selected bank sounds appear in native PRESET program names");
  select(0);check(native->get(cutoff)==31,"native PRESET loads selected external bank");
  command(3);check(openItem("B large"),"browser selects larger bank");
  check(effect->numPrograms==4&&native->get(cutoff)==31,"larger bank refresh preserves current sound in a valid retained slot");
  for(int n=0;n<1000&&cachedProgramCount.load()!=effect->numPrograms;++n)std::this_thread::sleep_for(std::chrono::milliseconds(1));
  check(cachedProgramCount.load()==4&&validReentrantNames.load(),"host refresh callback reentrantly reads the new program count and all names");
  select(2);check(native->get(cutoff)==73,"larger bank last sound reaches correct archive entry");
  command(3);check(openItem("C same size"),"browser selects smaller bank");
  check(effect->numPrograms==2&&dispatch(effGetProgramNameIndexed,2,0,externalName)==0,"smaller bank removes stale names and rejects removed program indices");
  select(0);check(native->get(cutoff)==81,"same preset filename in different bank loads correct sound");
  void* bankChunk=nullptr;auto bankBytes=dispatch(effGetChunk,0,0,&bankChunk);std::vector<uint8_t> savedBank((uint8_t*)bankChunk,(uint8_t*)bankChunk+bankBytes);
  command(3);openItem("D empty");check(native->get(cutoff)==81&&effect->numPrograms==2,"empty bank preserves current catalog and sound");
  command(3);openItem("E broken");check(native->get(cutoff)==81&&effect->numPrograms==2,"malformed bank preserves current catalog and sound");
  command(3);openItem("A small");select(0);check(native->get(cutoff)==31,"external bank A/B/A switching is stable");
  dispatch(effSetChunk,0,savedBank.size(),savedBank.data());waitNative();
  check(native->get(cutoff)==81&&native->displayText(id("active_bank_0"))=="C same size"&&dispatch(effGetProgram)==0,"project restore recovers bank identity and current native slot");
  auto removed=std::filesystem::path(argv[3])/"Content/Storage Tests/C same size.vitalbank";
  auto heldPath=removed;heldPath+=".test-unavailable";std::filesystem::rename(removed,heldPath);
  dispatch(effSetChunk,0,savedBank.size(),savedBank.data());waitNative();
  check(native->get(cutoff)==81&&native->displayText(id("library_loaded_0"))=="Same name","embedded project sound restores when original bank drive is unavailable");
  {AEffect* fresh=VSTPluginMain(displayHost);auto* instance=static_cast<Vitaleon*>(fresh->object);fresh->dispatcher(fresh,effOpen,0,0,nullptr,0);fresh->dispatcher(fresh,effSetSampleRate,0,0,nullptr,44100);fresh->dispatcher(fresh,effMainsChanged,0,1,nullptr,0);fresh->dispatcher(fresh,effSetChunk,0,savedBank.size(),savedBank.data(),0);
   for(int n=0;n<10000&&instance->busy();++n){fresh->processReplacing(fresh,nullptr,outputs,128);std::this_thread::sleep_for(std::chrono::milliseconds(1));}
   char retainedName[256]{};fresh->dispatcher(fresh,effGetProgramName,0,0,retainedName,0);
   check(!instance->busy()&&instance->get(cutoff)==81&&std::string(retainedName)=="[Current sound]","fresh instance restores missing-bank project into a valid current-sound slot");fresh->dispatcher(fresh,effClose,0,0,nullptr,0);}
  std::filesystem::rename(heldPath,removed);
  command(5);check(effect->numPrograms==12&&native->get(cutoff)==81,"Installed banks returns original catalog while retaining external sound");
  command(0);check(!native->displayText(id("storage_row_0")).empty(),"Drives rescans storage roots");
  openItem("Plugin Content");openItem("Storage Tests");openItem("Folder 0");bool emptyRows=true;for(int row=0;row<6;++row)emptyRows&=native->getNormalised(id("storage_available_"+std::to_string(row)))==0;
  check(emptyRows,"empty folder hides all six OPEN buttons and keeps navigation available");
  // Hearts follow the rows the list shows (user report: they kept the first list's state
  // while navigating). A folder holds no preset, so no row carries a heart and a tap on
  // one writes nothing.
  {bool noHearts=true;for(int row=0;row<6;++row)noHearts&=native->getNormalised(id("library_favourite_state_"+std::to_string(row)))==0.f;
   native->set(id("library_favourite_row_0"),1);waitNative();
   check(noHearts&&native->getNormalised(id("library_favourite_state_0"))==0.f,"rows without a preset carry no heart and a tap on one writes nothing");}
  command(0);
  // 0.3.19 library: a tapped button goes back to off, a bank opens like a folder,
  // its sounds are LOAD rows, UP leaves the bank, removable drives come first.
  {void* before=nullptr;auto beforeBytes=dispatch(effGetChunk,0,0,&before);std::vector<uint8_t> kept((uint8_t*)before,(uint8_t*)before+beforeBytes);
   check(native->getNormalised(id("storage_command_0"))==0,"a tapped library button returns to off");
   check(native->displayText(id("storage_row_0"))=="DRIVE"&&native->getNormalised(id("storage_available_0"))==0.5f,"the drive list shows kind and an OPEN row");
   // Plugin-list focus (user report): the drive browser frames the row the wheel points
   // at, already on start and after a manual load, not only the favourites view.
   check(native->getNormalised(id("library_favourite_row_state_0"))>0.9f,"the plugin list holds its focus on the first row from the start");
   // The wheel only focuses a drive; opening it stays a tap (or the wheel push).
   native->set(id("library_favourite_step"),1);
   for(int i=0;i<300;++i){effect->processReplacing(effect,nullptr,outputs,128);std::this_thread::sleep_for(std::chrono::milliseconds(1));}
   waitNative();
   check(native->displayText(id("storage_path_0"))=="Drives","the wheel focuses a drive but never opens it");
   openItem("Plugin Content");openItem("Storage Tests");
   // The folder has more than six entries: look through the pages.
   auto findRow=[&](const std::string& name){for(int page=0;page<10;++page){for(int row=0;row<6;++row)if(native->displayText(id("storage_row_"+std::to_string(row*2+1)))==name)return row;command(4);}return -1;};
   int bankAt=findRow("B large");bool bankRow=bankAt>=0&&native->displayText(id("storage_row_"+std::to_string(bankAt*2)))=="BANK"&&native->getNormalised(id("storage_available_"+std::to_string(bankAt)))==0.5f;
   check(bankRow,"a bank is listed by name without extension and offers OPEN");
   openItem("B large");
   check(native->displayText(id("storage_row_0"))=="SOUND"&&native->displayText(id("storage_row_1"))=="Same name"&&native->displayText(id("storage_row_3"))=="Sound 1"&&native->getNormalised(id("storage_available_1"))==1.0f&&native->getNormalised(id("storage_available_3"))==0,"an opened bank lists its sounds as LOAD rows");
   check(native->getNormalised(id("library_favourite_row_state_0"))>0.9f&&native->getNormalised(id("library_favourite_row_state_3"))<0.75f,"an opened bank focuses its first sound");
   native->set(id("library_favourite_step"),2);waitNative();
   check(native->getNormalised(id("library_favourite_row_state_2"))>0.9f&&native->getNormalised(id("library_favourite_row_state_0"))>0.4f&&native->getNormalised(id("library_favourite_row_state_0"))<0.75f,"the wheel walks the plugin list and the frame follows it");
   // Resting on a sound loads it without a tap: the wheel auditions the list.
   native->set(id("library_favourite_step"),1);
   for(int i=0;i<300;++i){effect->processReplacing(effect,nullptr,outputs,128);std::this_thread::sleep_for(std::chrono::milliseconds(1));}
   waitNative();
   check(native->testAssets().value("preset_name",std::string())=="Sound 1","the resting wheel loads the sound it points at");
   // Row tap and wheel push (user report: the push loaded the row the hardware focus sat
   // on, not the entry the frame showed). A tap only moves the cursor, the push loads what
   // the cursor points at -- whatever row the host focus happens to sit on.
   native->set(id("library_favourite_step"),2);waitNative();
   native->set(id("library_row_select_0"),1);waitNative();
   check(native->getInt(id("library_favourite_step"))==0&&native->getNormalised(id("library_favourite_row_state_0"))>0.9f&&native->getNormalised(id("library_favourite_row_state_2"))<0.75f,"a row tap moves the wheel to that row");
   check(native->testAssets().value("preset_name",std::string())=="Sound 1","a row tap leaves the sounding preset alone");
   native->set(id("library_row_enter"),1);
   for(int i=0;i<300;++i){effect->processReplacing(effect,nullptr,outputs,128);std::this_thread::sleep_for(std::chrono::milliseconds(1));}
   waitNative();
   check(native->testAssets().value("preset_name",std::string())=="Same name","the wheel push loads the entry the frame shows");
   command(7);check(native->getNormalised(id("library_favourite_row_state_1"))>0.9f&&native->getNormalised(id("library_favourite_row_state_2"))<0.75f&&native->getInt(id("library_favourite_step"))==1,"a row LOAD button moves the focus to the row it loads");
   check(native->get(cutoff)==72&&native->testAssets().value("preset_name",std::string())=="Sound 1","LOAD on a bank row loads that sound");
   command(1);bool back=findRow("B large")>=0;
   check(back,"UP leaves the bank and shows its folder again");
   check(vitaleon_storage::drivePriority("vfat")<vitaleon_storage::drivePriority("ext4")&&vitaleon_storage::drivePriority("exfat")==1,"removable file systems are listed before internal ones");
   {std::string path,type;check(vitaleon_storage::parseMount("98 61 8:17 / /media/USB\\040STICK rw,noexec - vfat /dev/sdb1 rw,fmask=0022",path,type)&&path=="/media/USB STICK"&&type=="vfat","mount lines give the path and the file system");}
   // Preset rows in the browser: an outline heart until the row's preset is marked, and
   // the marked one follows its row across the pages instead of staying on the first page.
   auto heartsText=[&]{std::vector<uint8_t> bytes;if(!mpc::readFile(native->testFavouritesPath(),bytes))return std::string();return std::string(bytes.begin(),bytes.end());};
   command(1);check(openItem("Presets"),"UP returns to the content folders");
   check(std::abs(native->getNormalised(id("library_favourite_state_0"))-.5f)<1e-6,"a preset row shows an outline heart");
   native->set(id("library_favourite_row_0"),1);waitNative();
   check(native->getNormalised(id("library_favourite_state_0"))>0.75f&&heartsText().find("01 Import Test.vital")!=std::string::npos&&heartsText().find("Browser Fixture")==std::string::npos,"a heart tap marks the preset the row shows");
   command(4);
   check(native->getNormalised(id("library_favourite_state_0"))<0.75f,"the hearts follow the rows of the next page");
   command(3);
   check(native->getNormalised(id("library_favourite_state_0"))>0.75f,"the marked preset keeps its heart on its own row");
   native->set(id("library_favourite_row_0"),1);waitNative();
   check(std::abs(native->getNormalised(id("library_favourite_state_0"))-.5f)<1e-6&&heartsText().find("01 Import Test.vital")==std::string::npos,"a second tap removes the heart again");
   command(5);command(0);dispatch(effSetChunk,0,kept.size(),kept.data());waitNative();}
  // Every rendered module/section must remap Q-Links to its actual parameters.
  auto spec=nlohmann::json::parse(surfaceMapJson);bool mapped=true;int sectionCount=0;nlohmann::json snapshots;int expectedSections=0;for(const auto& pageSpec:spec)expectedSections+=int(pageSpec["sections"].size());
  for(int page=0;page<int(spec.size());++page){native->set(id("ui_page"),float(page));
    for(int sec=0;sec<int(spec[page]["sections"].size());++sec){native->set(id("ui_section"),float(sec));waitNative();++sectionCount;
      int slot=0;for(const auto& value:spec[page]["sections"][sec]["items"]){std::string name=value;int target=-1;for(int p=0;p<native->numParams();++p)if(native->param(p).name==name)target=p;if(target<0){std::replace(name.begin(),name.end(),'_',' ');for(int p=0;p<native->numParams();++p)if(native->param(p).name==name)target=p;}mapped&=target>=0&&std::abs(native->getNormalised(id("ui_knob_"+std::to_string(slot)))-native->getNormalised(target))<1e-6;++slot;}
      if(argc>2){auto values=nlohmann::json::array();for(int p=0;p<native->numParams();++p)values.push_back({{"index",p},{"name",native->param(p).name},{"value",native->getNormalised(p)},{"display",native->displayText(p)}});snapshots[std::to_string(page)+"-"+std::to_string(sec)]=std::move(values);}
    }
  }
  check(mapped&&sectionCount==expectedSections,"all "+std::to_string(int(spec.size()))+" module views and "+std::to_string(expectedSections)+" sections map Q-Links to visible controls");
  // The device's strip writes the group's section handle. Opened that way, every
  // section of every page must map all eight Q-Links to the controls it shows, so
  // no knob can edit a neighbour section's parameter (0.3.38).
  {bool stripMapped=true;int stripOpened=0;
   for(int page=0;page<int(spec.size());++page){
     const int group=int(spec[page]["group"]);const int count=int(spec[page]["sections"].size());
     if(spec[page]["chart"].is_string()||count<2||spec[page].value("hidden",false))continue;
     int slotInGroup=0;for(int p=0;p<page;++p)if(int(spec[p]["group"])==group&&!spec[p].value("hidden",false))++slotInGroup;
     native->set(id("ui_gpage_"+std::to_string(group)),float(slotInGroup));
     for(int sec=0;sec<count;++sec){
       native->set(id("ui_gsec_"+std::to_string(group)),float(sec));waitNative();++stripOpened;
       if(native->getInt(id("ui_page"))!=page||native->getInt(id("ui_section"))!=sec){stripMapped=false;continue;}
       int slot=0;for(const auto& value:spec[page]["sections"][sec]["items"]){
         std::string name=value;int target=-1;for(int p=0;p<native->numParams();++p)if(native->param(p).name==name)target=p;
         if(target<0){std::replace(name.begin(),name.end(),'_',' ');for(int p=0;p<native->numParams();++p)if(native->param(p).name==name)target=p;}
         stripMapped&=target>=0&&std::abs(native->getNormalised(id("ui_knob_"+std::to_string(slot)))-native->getNormalised(target))<1e-6;++slot;}
     }
   }
   check(stripMapped&&stripOpened>0,"every section opened from its strip handle maps all Q-Links to that section's controls");}
  if(argc>2){std::ofstream f(std::string(argv[2])+"-surface.json");f<<snapshots.dump();}
  native->set(id("ui_page"),8);native->set(id("ui_section"),0);native->setNormalised(id("ui_knob_0"),.37f);check(std::abs(native->getNormalised(cutoff)-.37f)<1e-6,"filter cutoff Q-Link writes the actual full-engine filter");
  native->set(id("ui_page"),15);native->set(id("ui_section"),0);native->setNormalised(id("ui_knob_0"),.4f);check(std::abs(native->getNormalised(native->controlIndex("env_6_attack"))-.4f)<1e-6,"Envelope 6 view edits Envelope 6 through Q-Link");
  native->set(id("ui_page"),23);native->set(id("ui_section"),0);native->setNormalised(id("ui_knob_0"),.6f);check(std::abs(native->getNormalised(native->controlIndex("lfo_8_frequency"))-.6f)<1e-6,"LFO 8 view edits LFO 8 through Q-Link");
  // The sound parameter is announced once the control rests (0.3.23), not while it moves.
  for(int i=0;i<1000&&!native->testSlotsAtRest();++i){effect->processReplacing(effect,nullptr,outputs,128);std::this_thread::sleep_for(std::chrono::milliseconds(2));}
  check(native->testSlotsAtRest()&&automatedTarget.load()==native->controlIndex("lfo_8_frequency"),"Q-Link automation reports stable LFO 8 parameter rather than navigation proxy");
  // The Force paints the page and section the host selected before the plugin sees
  // the callback. A knob must resolve them from the host's own handles; otherwise
  // FILTER 2 quietly edits FILTER 1, and the slot jumps back when the page lands.
  {const int c2=native->controlIndex("filter_2_cutoff");
   native->set(id("ui_page"),8);native->set(id("ui_section"),0);
   native->publishNormalised(id("ui_gpage_2"),native->param(id("ui_gpage_2")).toNormalised(1));
   native->publishNormalised(id("ui_gsec_2"),native->param(id("ui_gsec_2")).toNormalised(0));
   const float before1=native->getNormalised(cutoff);
   native->setNormalised(id("ui_g2_slot_0"),.7f);
   check(native->getInt(id("ui_page"))==9&&std::abs(native->getNormalised(c2)-.7f)<1e-5&&std::abs(native->getNormalised(cutoff)-before1)<1e-6,
         "a Force Q-Link follows the FILTER 2 page the host shows, not the plugin's stale page");
   // The host's section strip selects ROUTING; Q-Link 2 must then edit blend,
   // not the SOUND section's cutoff, and the slot must show the target's text.
   native->publishNormalised(id("ui_gsec_2"),native->param(id("ui_gsec_2")).toNormalised(1));
   native->setNormalised(id("ui_g2_slot_1"),.4f);
   check(native->getInt(id("ui_section"))==1&&std::abs(native->getNormalised(native->controlIndex("filter_2_blend"))-.4f)<1e-5,
         "a Force section button steers the Q-Link to the section the host shows");
   check(native->displayText(id("ui_g2_slot_1"))==native->displayText(native->controlIndex("filter_2_blend")),
         "a Force Q-Link slot shows the target's value text, not the raw 0..1 proxy");
   // A Program/Track QControl writes the sound parameter directly (Q-Link 7 is
   // filter 2 cutoff by default). The page's slot must mirror that write.
   native->publishNormalised(id("ui_gsec_2"),native->param(id("ui_gsec_2")).toNormalised(0));
   const unsigned slots=slotAnnouncements.load();
   native->setNormalised(c2,.81f);
   for(int i=0;i<100&&slotAnnouncements.load()==slots;++i)std::this_thread::sleep_for(std::chrono::milliseconds(2));
   check(slotAnnouncements.load()>slots,
         "a Track QControl announces the automatable screen slot");
   check(std::abs(native->getNormalised(id("ui_g2_slot_0"))-.81f)<1e-6&&native->displayText(id("ui_g2_slot_0"))==native->displayText(c2),
         "a Track QControl on filter 2 cutoff moves the FILTER 2 screen knob and its display");
   // 0.3.48 (user report): the Force paints FILTER 1 before the plugin sees the
   // tab callback, so ui_page still says HOME. A Track QControl on filter 1
   // cutoff must still tell the FILTER screen knob (Group 2 Slot 1) about the
   // change; otherwise the knob stays at 0 while the sound follows the Q-Link.
   {const int c1=native->controlIndex("filter_1_cutoff");
    native->set(id("ui_page"),0);native->set(id("ui_section"),0);native->set(id("ui_group"),0);
    native->publishNormalised(id("ui_gpage_2"),native->param(id("ui_gpage_2")).toNormalised(0));
    native->publishNormalised(id("ui_gsec_2"),native->param(id("ui_gsec_2")).toNormalised(1));waitNative();
    native->publishNormalised(id("ui_gsec_2"),native->param(id("ui_gsec_2")).toNormalised(0));waitNative();
    const unsigned slots=slotAnnouncements.load();automatedTarget.store(-1);
    native->setNormalised(c1,.57f);
    for(int i=0;i<100&&(slotAnnouncements.load()==slots||automatedTarget.load()!=id("ui_g2_slot_0"));++i)std::this_thread::sleep_for(std::chrono::milliseconds(2));
    check(slotAnnouncements.load()>slots&&automatedTarget.load()==id("ui_g2_slot_0"),
          "a Track QControl tells the FILTER 1 screen knob, not the HOME duplicate of filter 1 cutoff");
    check(std::abs(native->getNormalised(id("ui_g2_slot_0"))-.57f)<1e-6&&native->displayText(id("ui_g2_slot_0"))==native->displayText(c1),
          "the stale-page filter knob shows the value the Track QControl wrote");}
   // The cached group targets can also be stale while the host's Group 2 Page
   // and Section handles already name FILTER 1 SOUND. Rebuild the mapping from
   // those handles before looking for the screen slot.
   {const int c1=native->controlIndex("filter_1_cutoff");
    native->set(id("ui_page"),0);native->set(id("ui_section"),0);native->set(id("ui_group"),0);
    native->publishNormalised(id("ui_gpage_2"),native->param(id("ui_gpage_2")).toNormalised(0));
    native->publishNormalised(id("ui_gsec_2"),native->param(id("ui_gsec_2")).toNormalised(0));waitNative();
    native->testSetGroupTarget(2,0,native->controlIndex("filter_2_blend"));
    const unsigned slots=slotAnnouncements.load();
    native->setNormalised(c1,.63f);
    for(int i=0;i<100&&slotAnnouncements.load()==slots;++i)std::this_thread::sleep_for(std::chrono::milliseconds(2));
    check(slotAnnouncements.load()>slots&&std::abs(native->getNormalised(id("ui_g2_slot_0"))-.63f)<1e-6,
          "a stale cached group target is rebuilt from the host page before the screen knob is notified");
    // The audio refresh itself must repair the target even when no parameter
    // changes (a note starts the audio thread after the Force painted the page).
    native->testSetGroupTarget(2,0,native->controlIndex("filter_2_blend"));
    native->testRefreshNavigation();
    check(std::abs(native->getNormalised(id("ui_g2_slot_0"))-native->getNormalised(c1))<1e-6,
          "the audio refresh repairs a stale group target without a parameter change");}
   // 0.3.48 (user report): a preset restores ui_page/ui_section without a
   // callback, so uiTargets_ can still hold HOME/PLAY while the host's section
   // handle already shows HOME/MACROS. The group Q-Link must use the group's
   // targets; before this fix it wrote Home Master and the macro slot snapped
   // back to 0.
   {const int macro=native->controlIndex("macro_control_1"),volume=native->controlIndex("volume");
    check(macro>=0&&volume>=0,"the home macro and master controls exist");
    native->set(id("ui_page"),0);native->set(id("ui_section"),0);native->set(id("ui_group"),0);
    native->publishNormalised(id("ui_gpage_0"),0);
    native->publishNormalised(id("ui_gsec_0"),0);waitNative();
    native->setNormalised(macro,0);native->setNormalised(volume,.25f);waitNative();
    // The restore writes the section parameters only; the host's own handle
    // already says MACROS (2).
    native->publishNormalised(id("ui_section"),native->param(id("ui_section")).toNormalised(2));
    native->publishNormalised(id("ui_gsec_0"),native->param(id("ui_gsec_0")).toNormalised(2));waitNative();
    const float masterBefore=native->getNormalised(volume);
    native->setNormalised(id("ui_g0_slot_0"),.7f);
    check(std::abs(native->getNormalised(macro)-.7f)<1e-5&&std::abs(native->getNormalised(volume)-masterBefore)<1e-6,
          "a group Q-Link follows the host section even when the restored UI section is stale");
    check(std::abs(native->getNormalised(id("ui_g0_slot_0"))-.7f)<1e-5,
          "the group Q-Link slot shows the macro value it just wrote");}
   // The MOD tab's bank belongs to group 4 even while the matrix (group 6) is on
   // screen, so its slot must show the matrix amount rather than the LFO's value.
   native->set(id("ui_page"),34);native->set(id("ui_section"),0);
   check(std::abs(native->getNormalised(id("ui_g4_slot_0"))-native->getNormalised(native->controlIndex("modulation_1_amount")))<1e-6&&
         native->displayText(id("ui_g4_slot_0"))==native->displayText(native->controlIndex("modulation_1_amount")),
         "the MOD tab's Q-Link slot shows the matrix amount on the matrix screen");}
  // The MOD tab hosts two groups on one Q-Link bank: a matrix knob write must
  // stay on the matrix page instead of pulling the LFO page back.
  native->set(id("ui_gpage_6"),0);native->set(id("ui_section"),0);
  const int modPage=native->getInt(id("ui_page"));
  check(native->getInt(id("ui_group"))==6&&modPage==34,"the OTHER group page shows the matrix");
  native->setNormalised(id("ui_g4_slot_0"),.8f);
  check(native->getInt(id("ui_page"))==modPage&&native->getInt(id("ui_group"))==6,"a MOD bank write keeps the matrix page");
  native->set(id("ui_gpage_0"),1);const int homePage=native->getInt(id("ui_page"));
  native->setNormalised(id("ui_g0_slot_0"),.5f);
  check(native->getInt(id("ui_page"))==homePage,"a single-group tab keeps its own page");
  // The MOD strip is one parameter, so it opens LFO 1 by default and only one
  // subtab can be selected.
  native->set(id("ui_mod_page"),0);
  check(native->getInt(id("ui_page"))==16,"MOD Page 0 opens LFO 1");
  native->set(id("ui_mod_page"),8);
  check(native->getInt(id("ui_page"))==34,"MOD Page 8 opens the matrix");
  native->set(id("ui_mod_page"),11);
  check(native->getInt(id("ui_page"))==37,"MOD Page 11 opens the modulation curve");
  // A strip button is one step of its parameter (SDK ui-reference 6.4). With the
  // page index space of every view (0..39) the four OSC buttons wrote step 13 and
  // every OSC page, and every Q-Link slot on it, edited oscillator 1.
  {const int g1=id("ui_gpage_1");check(native->param(g1).max==3,"the OSC strip has one step per page");
   effect->setParameter(effect,g1,1.0f/3.0f);native->set(id("ui_section"),0);waitNative();
   check(native->getInt(g1)==1&&native->getInt(id("ui_page"))==5,"pressing OSC 2 opens the Oscillator 2 page");
   // Phase moved to slot 5 of the SOUND section in 0.3.34, so the per-oscillator
   // phase knob is checked there rather than at PHASE slot 0.
   native->setNormalised(id("ui_g1_slot_5"),.3f);
   check(std::abs(native->getNormalised(native->controlIndex("osc_2_phase"))-.3f)<1e-5,"the phase knob on OSC 2 edits oscillator 2, not oscillator 1");
   effect->setParameter(effect,g1,0.0f);native->set(id("ui_section"),0);waitNative();
   native->setNormalised(id("ui_g1_slot_5"),.7f);
   check(std::abs(native->getNormalised(native->controlIndex("osc_1_phase"))-.7f)<1e-5,"the same phase knob follows the selected oscillator");}
  // The Force tab bar writes no page, so the plugin can still believe HOME (three
  // sections) while OSC 1 is on screen. Each group's strip writes its own 8-step
  // handle, and that tap must move the plugin onto the page before the section is
  // clamped to it.
  {native->set(id("ui_gpage_1"),0);native->set(id("ui_page"),0);native->set(id("ui_section"),0);
   native->set(id("ui_gsec_1"),3); // OSC 1, SPREAD
   check(native->getInt(id("ui_page"))==4&&native->getInt(id("ui_section"))==3,"a section button on the group's own handle opens that oscillator tab, not the stale page");
   native->set(id("ui_gsec_1"),5); // OSC 1, SPECTRAL (the table list is in SOUND now)
   check(native->getInt(id("ui_page"))==4&&native->getInt(id("ui_section"))==5,"the last section of an oscillator page stays selected");
   native->set(id("ui_gsec_1"),0); // OSC 1, SOUND
   check(native->getInt(id("ui_page"))==4&&native->getInt(id("ui_section"))==0,"SOUND is selectable, not just the sections above it");
   check(native->getInt(id("ui_gsec_1"))==0,"the strip stays on SOUND after its tap");
   // The host lights the button whose id equals the step and swallows a tap on the
   // one it still holds, so the handle must follow sections the plugin sets itself.
   native->set(id("ui_section"),3);waitNative();
   check(native->getInt(id("ui_gsec_1"))==3,"the strip follows a section the plugin changed");
   native->set(id("ui_page"),0);native->set(id("ui_section"),0);}
  // A page or section change publishes its slot values and redraws the page. It must
  // not announce the slot proxies as automation: the Force's Q-Link Learn adds every
  // parameter announced while Learn is engaged, so a FILTER page would learn its six
  // UI Controls, six group slots and the target instead of just the target.
  {native->testClearLive();std::this_thread::sleep_for(std::chrono::milliseconds(80));native->testClearLive();
   native->set(id("ui_page"),0);waitNative();
   native->set(id("ui_page"),4);waitNative();
   unsigned proxies=proxyAnnouncements.load();
   native->set(id("ui_section"),0);waitNative();
   const int level=native->controlIndex("osc_1_level");
   check(std::abs(native->getNormalised(id("ui_g1_slot_1"))-native->getNormalised(level))<1e-6,
         "a section change puts its controls into the Q-Link slots");
   check(proxyAnnouncements.load()==proxies,"a page or section change does not announce its proxy slots to Q-Link Learn");
   // The Force prints the mapped parameter's name in its Q-Link strip. The slots
   // are proxies, so they must be renamed after the control they turn.
   auto slotName=[&](int slot){return native->param(id("ui_g1_slot_"+std::to_string(slot))).name;};
   for(int i=0;i<200&&slotName(0)!="Wave Frame";++i)std::this_thread::sleep_for(std::chrono::milliseconds(2));
   check(slotName(0)=="Wave Frame","the Q-Link strip names the control a slot turns, not the proxy");
   native->set(id("ui_section"),2);waitNative(); // OSC 1 > UNISON
   for(int i=0;i<200&&slotName(0)!="Unison";++i)std::this_thread::sleep_for(std::chrono::milliseconds(2));
   check(slotName(0)=="Unison","the Q-Link names follow a section change");
   native->set(id("ui_section"),0);native->set(id("ui_page"),0);waitNative();}
  // The preset selector is a run-time list, so the host turns it as a continuous
  // parameter: one coarse wheel click still moves it by one entry.
  {
    const int sel=id("preset_select");
    auto pause=[](){std::this_thread::sleep_for(std::chrono::milliseconds(30));};
    // A jump (preset load, list change) stays absolute.
    pause();native->setNormalised(sel,1.0f);pause();native->setNormalised(sel,0.0f);
    check(native->getInt(sel)==0,"a jump in a run-time list stays absolute");
    pause();native->setNormalised(sel,0.01f);
    check(native->getInt(sel)==1,"one data wheel click moves a run-time list by one entry");
    native->setNormalised(sel,0.01f);
    check(native->getInt(sel)==1,"a click the host reports twice moves the list once");
    pause();native->setNormalised(sel,0.02f);
    check(native->getInt(sel)==2,"the next click moves the list again");
    pause();native->setNormalised(sel,0.01f);
    check(native->getInt(sel)==1,"a reverse click moves the list back");
    // A drag reports a stream of changes: the list follows the travel and must not
    // step once per report.
    native->setNormalised(sel,0.02f);native->setNormalised(sel,0.03f);native->setNormalised(sel,0.04f);
    check(native->getInt(sel)==1,"a drag does not step once per report");
    native->setNormalised(sel,0.22f);
    check(native->getInt(sel)>=2,"the drag keeps following the travel");
    pause();native->setNormalised(sel,0.9f);
    check(native->getInt(sel)>=8,"a jump in a run-time list stays absolute again");
  }
  // 0.3.35 table picker, the seventh section of each oscillator page since 0.3.36.
  // The wheel moves one cursor entry per click and loads the entry it lands on; a row
  // tap loads at once too.
  {
    const int open=id("table_open_1"),step=id("table_view_step"),table=id("table_1");
    auto idle=[&](int blocks){for(int i=0;i<blocks;++i){effect->processReplacing(effect,nullptr,outputs,128);std::this_thread::sleep_for(std::chrono::milliseconds(2));}};
    auto click=[&]{native->set(step,native->getInt(step)+1);};
    auto loaded=[&](int entry){for(int i=0;i<400&&native->getInt(table)!=entry;++i)idle(1);return native->getInt(table)==entry;};
    // The fixture ships no wavetables, so the view is tested against ten small ones.
    auto writeTable=[&](const std::filesystem::path& path){
      std::vector<uint8_t> bytes;auto put32=[&](uint32_t v){for(int i=0;i<4;++i)bytes.push_back(uint8_t(v>>(8*i)));};
      auto put16=[&](uint16_t v){for(int i=0;i<2;++i)bytes.push_back(uint8_t(v>>(8*i)));};
      const int frames=2048;bytes.insert(bytes.end(),{'R','I','F','F'});put32(uint32_t(36+frames*2));
      bytes.insert(bytes.end(),{'W','A','V','E','f','m','t',' '});put32(16);put16(1);put16(1);put32(44100);put32(44100*2);put16(2);put16(16);
      bytes.insert(bytes.end(),{'d','a','t','a'});put32(uint32_t(frames*2));
      for(int i=0;i<frames;++i)put16(uint16_t(int16_t(std::lround((i/(double)frames*2-1)*8000))));
      std::ofstream(path.string(),std::ios::binary).write(reinterpret_cast<const char*>(bytes.data()),std::streamsize(bytes.size()));
    };
    auto folder=std::filesystem::path(argv[3])/"Content/Wavetables/Test";
    std::filesystem::create_directories(folder);
    for(int i=0;i<10;++i)writeTable(folder/("Test Table "+std::to_string(i+1)+".wav"));
    native->set(id("table_command_2"),1);waitNative();
    native->set(open,1);waitNative();
    check(native->getInt(open)==0&&native->getInt(id("ui_page"))==4&&native->getInt(id("ui_section"))==0,"the table button opens the oscillator's SOUND section, where the list now is, and sets itself back");
    check(native->testTableCount()==11&&native->displayText(id("table_row_0_name"))=="Built-in / current","the table list starts with the built-in entry");
    const std::string firstName=native->displayText(id("table_row_1_name"));
    check(firstName=="Test Table 1"&&native->displayText(id("table_row_1_folder"))=="Test","the table rows carry the installed names and their folder");
    click();
    check(native->testTableCursor()==1,"one data wheel click moves the table cursor by one entry");
    check(loaded(1),"the entry under the wheel loads at once");
    check(native->displayText(step)==std::to_string(native->testTableCursor()+1)+"/"+std::to_string(native->testTableCount()),"the table tile shows its position in the list");
    check(native->displayText(id("display_table_name_1"))==firstName,"the oscillator names the table it loaded");
    // A quick spin: three clicks coalesce to the table it lands on.
    click();click();click();
    check(native->testTableCursor()==4,"a quick spin moves the cursor once per click");
    check(loaded(4),"a quick spin loads only the table it lands on");
    // A jump on the knob is absolute: the value is the entry itself.
    native->set(step,6);waitNative();
    check(native->testTableCursor()==6&&loaded(6),"a step jump selects that entry and loads it");
    check(native->getInt(id("table_view_page"))==1,"a step jump pages to the entry's page");
    native->set(step,2);waitNative();
    check(native->testTableCursor()==2&&loaded(2),"a lower step goes back to the earlier entry");
    native->set(id("table_row_2"),1);waitNative();
    check(native->getInt(table)==2&&native->testTableCursor()==2,"a row button loads that table at once");
    native->set(id("table_command_1"),1);waitNative();
    check(native->getInt(id("table_view_page"))==1&&!native->displayText(id("table_row_0_name")).empty(),"NEXT shows the next page of tables");
    const int before=native->testTableCount();
    writeTable(folder/"Test Reload.wav");
    native->set(id("table_command_2"),1);waitNative();
    check(native->testTableCount()==before+1,"RELOAD picks up a table copied into the Content folder");
    std::filesystem::remove_all(folder);native->set(id("table_command_2"),1);waitNative();
    check(native->testTableCount()==1,"RELOAD drops tables that were removed again");
    native->set(id("table_command_3"),1);waitNative();
    check(native->getInt(table)==0&&native->testTableCursor()==0&&native->getInt(id("table_view_page"))==0,"BUILT-IN returns to the built-in table");
  }
  // 0.3.44 sample picker: the SAMPLE page's file fader became the same list. The
  // fixture ships ten samples, so the list has the built-in entry and ten files.
  {
    const int step=id("sample_view_step"),sample=id("sample_select");
    auto idle=[&](int blocks){for(int i=0;i<blocks;++i){effect->processReplacing(effect,nullptr,outputs,128);std::this_thread::sleep_for(std::chrono::milliseconds(2));}};
    auto loaded=[&](int entry){for(int i=0;i<400&&native->getInt(sample)!=entry;++i)idle(1);return native->getInt(sample)==entry;};
    check(native->testSampleCount()==11&&native->displayText(id("sample_row_0_name"))=="Built-in / current"&&native->displayText(id("sample_row_1_folder"))=="Test","the sample list starts with the built-in entry and names the installed folder");
    check(native->displayText(id("sample_row_1_name"))=="Test Sample 1","the sample rows carry the installed names");
    check(native->displayText(id("sample_position"))=="Page 1/2  1/11","the sample list names its page and position");
    native->set(step,1);waitNative();
    check(native->testSampleCursor()==1&&loaded(1)&&std::abs(native->getNormalised(id("sample_row_1_state"))-1.0f)<1e-4,"a step jump loads the sample at once and marks its row");
    check(native->displayText(step)=="2/11","the sample tile shows its position in the list");
    native->set(step,native->getInt(step)+1);waitNative();
    check(native->testSampleCursor()==2&&loaded(2),"one data wheel click moves the sample list by one entry and loads it");
    native->set(id("sample_row_4"),1);waitNative();
    check(native->testSampleCursor()==4&&loaded(4),"a sample row tap loads that entry at once");
    native->set(step,8);waitNative();
    check(native->testSampleCursor()==8&&loaded(8)&&native->displayText(id("sample_position"))=="Page 2/2  9/11","a jump past the sixth sample pages the sample list");
    check(native->displayText(id("sample_row_0_name"))=="Test Sample 5","the second sample page starts at the seventh entry");
    native->set(step,0);waitNative();
    check(native->testSampleCursor()==0&&loaded(0),"the built-in entry stays selectable");
  }
  // Each page keeps the subtab it was left on: OSC 1 > PHASE > OSC 2 > OSC 1.
  native->set(id("ui_gpage_1"),0);native->set(id("ui_section"),1);
  native->set(id("ui_gpage_1"),1);native->set(id("ui_section"),2);
  native->set(id("ui_gpage_1"),0);
  check(native->getInt(id("ui_section"))==1,"OSC 1 returns to the subtab it was left on");
  native->set(id("ui_gpage_1"),1);
  check(native->getInt(id("ui_section"))==2,"OSC 2 keeps its subtab too");
  native->set(id("ui_gpage_1"),0);native->set(id("ui_section"),0);
  // 0.3.22: knobs and faders on screen are bound to their Q-Link slot, so the host moves
  // the control it wrote. 0.3.23: while a control moves, the plugin calls the host not
  // once (0.3.21 redrew the page on every change and all controls stuttered; 0.3.22 sent
  // audioMasterAutomate on every change and the controls felt sluggish on the device).
  {native->set(id("visuals"),0);native->set(id("ui_page"),0);native->set(id("ui_section"),0);
   auto idle=[&](int blocks){for(int i=0;i<blocks;++i){effect->processReplacing(effect,nullptr,outputs,128);std::this_thread::sleep_for(std::chrono::milliseconds(2));}};
   auto rest=[&]{for(int i=0;i<1000&&!native->testSlotsAtRest();++i)idle(1);idle(20);};
   auto named=[&](const std::string& name){for(int p=0;p<native->numParams();++p)if(native->param(p).name==name)return p;return -1;};
   int knob=id("ui_knob_0"),sound=id("home_0"),volume=native->controlIndex("volume");effect->setParameter(effect,knob,.5f);rest();
   unsigned shown=displayUpdates.load(),calls=automateCalls.load();float turned=.8f;automatedTarget.store(-1);
   for(int step=1;step<=20;++step){effect->setParameter(effect,knob,.5f+step*.015f);idle(2);}
   std::this_thread::sleep_for(std::chrono::milliseconds(60));
   check(displayUpdates.load()==shown,"a moving control does not redraw the page");
   check(automateCalls.load()>calls,"a moving control follows on the host while it turns");
   check(std::abs(native->getNormalised(sound)-turned)<1e-5&&std::abs(effect->getParameter(effect,knob)-turned)<1e-5,"a Q-Link turn reaches the sound and the slot keeps the value the host wrote");
   rest();
   check(automateCalls.load()>=calls+1&&automatedTarget.load()==volume&&displayUpdates.load()==shown,"a rested control announces its sound parameter and keeps the page unredrawn");
   check(native->getInt(id("ui_bank"))==0,"the first four Q-Links are group 1");
   // Another knob group: the frame parameter is announced at once, the page redrawn at rest.
   unsigned framed=readoutUpdates.load();shown=displayUpdates.load();
   for(int step=0;step<10;++step){effect->setParameter(effect,id("ui_knob_5"),.3f+step*.01f);idle(2);}
   check(native->getInt(id("ui_bank"))==1&&readoutUpdates.load()==framed+1&&displayUpdates.load()==shown,"a knob of the second group moves the Q-Link frame without a page redraw while it turns");
   rest();check(displayUpdates.load()==shown+1,"the page is redrawn once after the knob group changed and the control rests");
   effect->setParameter(effect,knob,turned);rest();check(native->getInt(id("ui_bank"))==0,"a knob of the first group moves the frame back");
   // Small Q-Link increments on a stepped control add up instead of snapping back to the step.
   {int voices=named("Voices"),slot=id("ui_knob_1");native->set(voices,4);idle(10);float start=effect->getParameter(effect,slot);int count=native->getInt(voices);
    for(int step=1;step<=24;++step){effect->setParameter(effect,slot,effect->getParameter(effect,slot)+.004f);idle(3);}
    check(std::abs(effect->getParameter(effect,slot)-(start+.096f))<1e-4&&native->getInt(voices)==count+1,"small Q-Link increments on a stepped control add up");rest();
    // 0.3.24: the voice control ends at eight, also for a project saved with more.
    effect->setParameter(effect,voices,1.0f);check(native->getInt(voices)==8&&native->param(voices).max==8,"the voice control ends at eight voices");
    {native->set(voices,3);rest();auto saved=native->internalSaveState();std::vector<uint8_t> chunk(saved.begin(),saved.end());
     const std::string key=std::string(1,char(6))+"voices";auto at=std::search(chunk.begin(),chunk.end(),key.begin(),key.end());bool found=at!=chunk.end();
     if(found){size_t pos=size_t(at-chunk.begin())+key.size();float plain=24.0f,norm=23.0f/31.0f;std::memcpy(&chunk[pos],&plain,4);std::memcpy(&chunk[pos+4],&norm,4);}
     bool accepted=found&&native->internalLoadState(chunk.data(),chunk.size());for(int i=0;i<3000&&native->busy();++i)idle(1);rest();
     check(found&&accepted&&native->getInt(voices)==8,"a project saved with 24 voices is restored at eight");}}
   // A list on screen is bound to its own parameter: the host hears of its step at once.
   native->set(id("ui_page"),16);native->set(id("ui_section"),0);idle(20);int list=named("LFO sync");
   bool stepped=list>=0&&native->param(list).kind!=mpc::Param::Kind::Float;float old=stepped?native->getNormalised(list):0;automatedTarget.store(-1);
   effect->setParameter(effect,id("ui_knob_1"),old>.5f?0.0f:1.0f);for(int i=0;i<100&&automatedTarget.load()<0;++i)idle(1);
   check(stepped&&native->getNormalised(list)!=old&&automatedTarget.load()==list,"a list turned by Q-Link is announced to the host for redrawing");
   rest();native->set(id("ui_page"),0);native->set(id("visuals"),1);}
  // Single .vital files on any drive: tap = load, folder becomes the PRESET list.
  command(0);openItem("Plugin Content");openItem("Storage Tests");openItem("Loose Sounds");
  check(openItem("Second loose"),"browser lists single .vital files");
  check(native->get(cutoff)==53&&native->displayText(id("library_loaded_0"))=="Second loose","tapping a single .vital file loads that sound");
  check(native->displayText(id("load_status")).find("Loaded with changes")==0,"status names what a tolerant import left out");
  check(native->displayText(id("active_bank_0"))=="Loose Sounds"&&dispatch(effGetProgramNameIndexed,0,0,externalName)==1&&std::string(externalName)=="First loose","folder of loose sounds becomes the native PRESET list");
  select(0);check(native->get(cutoff)==52&&native->displayText(id("load_status"))=="Loaded: First loose","other sounds of that folder load from PRESET");
  {void* chunk2=nullptr;auto n2=dispatch(effGetChunk,0,0,&chunk2);std::vector<uint8_t> saved((uint8_t*)chunk2,(uint8_t*)chunk2+n2);command(5);
   dispatch(effSetChunk,0,saved.size(),saved.data());waitNative();
   check(native->get(cutoff)==52&&native->displayText(id("active_bank_0"))=="Loose Sounds","project restore recovers a folder-based sound list");}
  // Matrix: PICK on a row -> group page -> entry page -> back on the row's matrix page.
  {int matrix=-1,groups=-1,targets=-1;for(int page=0;page<int(spec.size());++page){if(!spec[page]["chart"].is_string())continue;std::string chart=spec[page]["chart"];if(chart=="mxtable")matrix=page;if(chart=="pickgroup")groups=page;if(chart=="picktarget")targets=page;}
   check(matrix>=0&&groups>=0&&targets>=0&&spec[groups]["hidden"]==true&&spec[targets]["hidden"]==true,"matrix table and hidden picker views exist");
   native->set(id("ui_page"),float(matrix));waitNative();native->set(id("ui_pick"),10);waitNative();
   check(native->getInt(id("ui_page"))==groups&&native->getInt(id("ui_section"))==0&&native->getInt(id("edit_route"))==10&&native->getInt(id("ui_pick"))==0,"PICK on a matrix row selects that route, opens the group page and re-arms itself");
   native->set(id("ui_section"),3);waitNative();
   check(native->getInt(id("ui_page"))==targets&&native->getInt(id("ui_section"))==3,"a group button opens that group's entries");
   int proxy=id("edit_route_1"),real=id("route_10_destination");native->set(proxy,57);waitNative();
   check(native->getInt(real)==57&&native->getInt(id("ui_page"))==matrix&&native->getInt(id("ui_section"))==1,"choosing an entry sets that route's target and returns to its matrix page");
   native->set(id("ui_pick"),10);waitNative();check(native->getInt(id("ui_page"))==groups,"the same row can be picked again");native->set(proxy,0);waitNative();
   check(native->getInt(real)==0&&native->getInt(id("ui_page"))==matrix,"NO TARGET clears the route and returns to the matrix");
   native->set(id("ui_group"),0);waitNative();native->set(id("ui_group"),6);waitNative();
   check(native->getInt(id("ui_page"))==matrix,"the OTHER group remembers the matrix, never a hidden picker view");
   native->set(id("ui_page"),0);waitNative();}
  // Live graphs (0.3.18): a changed picture asks the host for ONE display update;
  // readouts are never sent as single parameter notifications (they delayed the
  // MPC's audio callback), and a picture that does not change asks for nothing.
  {native->set(id("ui_page"),4);waitNative();for(int i=0;i<120;++i){effect->processReplacing(effect,nullptr,outputs,128);std::this_thread::sleep_for(std::chrono::milliseconds(2));}
   unsigned single=displayAnnouncements.load(),shown=displayUpdates.load();int frame=native->controlIndex("osc_1_wave_frame");native->set(frame,native->get(frame)<100?170.0f:20.0f);
   for(int i=0;i<2000&&displayUpdates.load()==shown;++i){effect->processReplacing(effect,nullptr,outputs,128);std::this_thread::sleep_for(std::chrono::milliseconds(2));}
   check(displayUpdates.load()>shown,"a changed oscillator graph asks the host for a display update");
   for(int i=0;i<150;++i){effect->processReplacing(effect,nullptr,outputs,128);std::this_thread::sleep_for(std::chrono::milliseconds(2));}
   unsigned still=displayUpdates.load();
   for(int i=0;i<200;++i){effect->processReplacing(effect,nullptr,outputs,128);std::this_thread::sleep_for(std::chrono::milliseconds(2));}
   check(displayUpdates.load()==still,"a graph that does not change asks for nothing");
   check(displayAnnouncements.load()==single,"graph readouts are never sent as single parameter notifications");
   // Columns 97-128 live in the second readout block; the frame is moved to a second shape so both blocks must follow.
   auto column=[&](int c){return native->getNormalised(c<96?id("display_wave_0_0")+c:id("display_wave_bank_0_0")+c-96);};
   std::array<float,128> first{};for(int c=0;c<128;++c)first[size_t(c)]=column(c);
   native->set(frame,60.0f);for(int i=0;i<150;++i){effect->processReplacing(effect,nullptr,outputs,128);std::this_thread::sleep_for(std::chrono::milliseconds(2));}
   int low=0,high=0;for(int c=0;c<128;++c)if(column(c)!=first[size_t(c)])(c<96?low:high)++;
   check(low>8&&high>2,"the oscillator graph is written in 128 columns across both readout blocks");
   // Regression: the Force tab bar is native and writes no page (CHANGELOG 0.3.32),
   // so the plugin can believe a different page is on screen. Every oscillator graph
   // must still be current, or OSC 1 stays blank on its first visit and OSC 2/3 keep
   // their zeroed columns until their page is left and entered again.
   native->set(id("ui_page"),0);
   for(int i=0;i<100;++i){effect->processReplacing(effect,nullptr,outputs,128);std::this_thread::sleep_for(std::chrono::milliseconds(2));}
   auto oscColumn=[&](int osc,int c){return native->getNormalised((c<96?id("display_wave_"+std::to_string(osc)+"_0"):id("display_wave_bank_"+std::to_string(osc)+"_0"))+c-(c<96?0:96));};
   std::string spreads;
   for(int o=0;o<3;++o){float lo=1,hi=0;for(int c=0;c<128;++c){const float v=oscColumn(o,c);lo=std::min(lo,v);hi=std::max(hi,v);}spreads+=" osc"+std::to_string(o+1)+"="+std::to_string(hi-lo);
    check(hi-lo>0.25f,"oscillator "+std::to_string(o+1)+" graph is current while another page is on screen");}
   std::cout<<"graph_spreads"<<spreads<<std::endl;
   check(!displayOnAudio.load(),"display updates never run on the audio callback");}
  check(native->testSplitActive()&&effect->initialDelay==128,"effect chain runs on the worker thread and the 128-sample latency is reported");
  // CPU guard: an overloaded engine steals voices instead of dropping out, and recovers.
  {struct Ev6{int32_t n;intptr_t reserved;VstEvent* events[6];};VstMidiEvent notes[6]{};Ev6 chord{};
   for(int i=0;i<6;++i){notes[i].type=kVstMidiType;notes[i].byteSize=sizeof(VstMidiEvent);notes[i].midiData[0]=char(0x90);notes[i].midiData[1]=char(48+i*3);notes[i].midiData[2]=100;chord.events[i]=reinterpret_cast<VstEvent*>(&notes[i]);}chord.n=6;
   native->set(Vitaleon::Voices,3);for(int i=0;i<4;++i)effect->processReplacing(effect,nullptr,outputs,128);
   native->set(Vitaleon::Voices,8);dispatch(effProcessEvents,0,0,&chord);for(int i=0;i<20;++i)effect->processReplacing(effect,nullptr,outputs,128);
   check(native->testDynamicVoices()==8,"CPU guard leaves the voice limit alone at normal load; a raised voice count applies at once");
   native->testLoad_.store(.95f);for(int i=0;i<400;++i)effect->processReplacing(effect,nullptr,outputs,128);
   check(native->testDynamicVoices()==2,"sustained overload steps the voice limit down to one pair");
   bool guardFinite=true;for(int n=0;n<128;++n)guardFinite&=std::isfinite(left[n])&&std::isfinite(right[n]);check(guardFinite,"audio stays finite while voices are stolen");
   native->testLoad_.store(.2f);for(int i=0;i<int(44100*10/128);++i)effect->processReplacing(effect,nullptr,outputs,128);
   check(native->testDynamicVoices()==8,"the voice limit recovers after calm seconds");
   native->testLoad_.store(-1.0f);for(int i=0;i<6;++i)notes[i].midiData[0]=char(0x80);dispatch(effProcessEvents,0,0,&chord);
   {Ev6 off{};VstMidiEvent cc{};cc.type=kVstMidiType;cc.byteSize=sizeof(VstMidiEvent);cc.midiData[0]=char(0xb0);cc.midiData[1]=120;off.events[0]=reinterpret_cast<VstEvent*>(&cc);off.n=1;dispatch(effProcessEvents,0,0,&off);}
   for(int i=0;i<30;++i)effect->processReplacing(effect,nullptr,outputs,128);}
  // Idle sleep: silence parks the engine, the next note wakes it in the same callback.
  {struct Ev{int32_t n;intptr_t reserved;VstEvent* events[1];};VstMidiEvent m{};m.type=kVstMidiType;m.byteSize=sizeof(VstMidiEvent);m.midiData[1]=60;m.midiData[2]=100;Ev ev{};ev.events[0]=reinterpret_cast<VstEvent*>(&m);ev.n=1;
   m.midiData[0]=char(0xb0);m.midiData[1]=120;dispatch(effProcessEvents,0,0,&ev);effect->processReplacing(effect,nullptr,outputs,128);
   check(!native->testAsleep(),"engine is awake right after a MIDI event");
   for(int i=0;i<2400;++i)effect->processReplacing(effect,nullptr,outputs,128);
   bool silent=true;for(int n=0;n<128;++n)silent&=left[n]==0&&right[n]==0;
   check(native->testAsleep()&&silent,"engine sleeps after sustained silence with no active voice");
   m.midiData[0]=char(0x90);m.midiData[1]=60;dispatch(effProcessEvents,0,0,&ev);double energy=0;
   for(int i=0;i<20;++i){effect->processReplacing(effect,nullptr,outputs,128);if(i==0)check(!native->testAsleep(),"note-on wakes the engine in the same callback");for(int n=0;n<128;++n)energy+=double(left[n])*left[n];}
   check(energy>1e-6,"woken engine renders the note");
   m.midiData[0]=char(0x80);dispatch(effProcessEvents,0,0,&ev);}
  // LIBRARY > INIT (0.3.45): the command at the end of the parameter list restores
  // the Init sound: every control to its Init value, then tables, sample and curves.
  {
    const int init=id("library_init");
    const int cutoffId=native->controlIndex("filter_1_cutoff"),levelId=native->controlIndex("osc_1_level");
    check(cutoffId>=0&&levelId>=0,"the INIT test controls exist");
    const float cutoffInit=native->param(cutoffId).def,levelInit=native->param(levelId).def;
    native->set(cutoffId,cutoffInit==20.0f?30.0f:20.0f);
    native->set(levelId,levelInit>.5f?.2f:.9f);
    native->set(Vitaleon::Voices,3);
    native->set(id("sample_row_4"),1);waitNative();
    check(native->get(Vitaleon::Voices)==3&&native->getInt(id("sample_select"))==4,"controls leave their Init values before INIT");
    native->set(init,1);waitNative();
    check(native->getInt(init)==0,"the INIT button returns itself to 0");
    check(std::abs(native->get(cutoffId)-cutoffInit)<1e-4&&std::abs(native->get(levelId)-levelInit)<1e-4&&native->get(Vitaleon::Voices)==8,"INIT puts every control back to its Init value");
    check(native->getInt(id("sample_select"))==0&&native->displayText(id("library_loaded_0"))=="Init","INIT resets the sample and names the sound Init");
  }
  // 0.3.46: the two filter-input switches are one routing choice. Turning one on clears
  // the other, so the screen can never show the silent both-on state.
  {const int in1=native->controlIndex("filter_1_filter_input"),in2=native->controlIndex("filter_2_filter_input");
   check(in1>=0&&in2>=0,"the filter input controls exist");
   native->set(in1,1);waitNative();
   check(native->getBool(in1)==1&&native->getBool(in2)==0,"the F1 input switch leaves the F2 switch off");
   native->set(in2,1);waitNative();
   check(native->getBool(in2)==1&&native->getBool(in1)==0,"the F2 input switch clears the F1 switch");
   native->set(in2,0);waitNative();
   check(native->getBool(in1)==0&&native->getBool(in2)==0,"turning the lit switch off returns to parallel");}
  // 0.3.46: the ROUTING page cycles each source and prints the live path.
  {const int destination=native->controlIndex("osc_1_destination"),cycle=id("route_next_osc_1");
   native->set(destination,0);waitNative();
   const char* steps[4]={"FILTER 2","FILTER 1+2","FX (NO FILTER)","FILTER 1"};
   for(const char* step:steps){
     native->set(cycle,1);waitNative();
     check(native->displayText(id("route_text_osc_1"))==step,"the routing page cycles the source destination");
     check(native->getBool(cycle)==0,"the routing cycle button returns to 0");}
   const int mode=id("route_mode_text"),first=native->controlIndex("filter_1_filter_input"),second=native->controlIndex("filter_2_filter_input");
   native->set(first,0);native->set(second,0);waitNative();
   check(native->displayText(mode)=="PARALLEL","the routing page names the parallel path");
   native->set(second,1);waitNative();
   check(native->displayText(mode)=="F1 > F2","the routing page names F1 into F2");
   native->set(first,1);waitNative();
   check(native->displayText(mode)=="F2 > F1","the routing page names F2 into F1");
   native->set(first,0);waitNative();}
  // 0.3.47 (user report): the ROUTING page is a radio. The three modes and the
  // four destinations per source light exactly the chosen state, a direct engine
  // write moves the highlight, and tapping the lit choice leaves it lit.
  {const int parallel=id("route_mode_parallel"),f1f2=id("route_mode_f1f2"),f2f1=id("route_mode_f2f1");
   const int filterOn1=native->controlIndex("filter_1_on"),filterOn2=native->controlIndex("filter_2_on");
   const int picks[4][4]={
     {id("route_pick_osc_1_filter_1"),id("route_pick_osc_1_filter_2"),id("route_pick_osc_1_both"),id("route_pick_osc_1_fx")},
     {id("route_pick_osc_2_filter_1"),id("route_pick_osc_2_filter_2"),id("route_pick_osc_2_both"),id("route_pick_osc_2_fx")},
     {id("route_pick_osc_3_filter_1"),id("route_pick_osc_3_filter_2"),id("route_pick_osc_3_both"),id("route_pick_osc_3_fx")},
     {id("route_pick_sample_filter_1"),id("route_pick_sample_filter_2"),id("route_pick_sample_both"),id("route_pick_sample_fx")}};
   const int destinations[4]={native->controlIndex("osc_1_destination"),native->controlIndex("osc_2_destination"),
                              native->controlIndex("osc_3_destination"),native->controlIndex("sample_destination")};
   check(parallel>=0&&f1f2>=0&&f2f1>=0&&destinations[0]>=0&&filterOn1>=0&&filterOn2>=0,"the routing radio controls exist");
   for(int i=0;i<4;++i)for(int k=0;k<4;++k)check(picks[i][k]>=0,"every source has four destination buttons");
   native->set(destinations[0],0);waitNative();
   check(native->getBool(picks[0][0])==1&&native->getBool(picks[0][1])==0&&native->getBool(picks[0][2])==0&&native->getBool(picks[0][3])==0,
         "the routing page lights the destination the engine plays");
   native->set(picks[0][1],1);waitNative();
   check(native->getInt(destinations[0])==1&&native->getBool(picks[0][1])==1&&native->getBool(picks[0][0])==0,
         "a destination button sets the engine destination and clears its siblings");
   native->set(destinations[0],2);waitNative();
   check(native->getBool(picks[0][2])==1&&native->getBool(picks[0][1])==0,
         "a preset or Q-Link destination moves the routing highlight");
   native->set(picks[0][2],0);waitNative();
   check(native->getBool(picks[0][2])==1&&native->getInt(destinations[0])==2,
         "tapping the lit routing choice keeps it lit");
   native->set(picks[0][3],1);waitNative();
   check(native->getBool(picks[0][3])==1&&native->getInt(destinations[0])==3,"the FX destination button reaches the engine");
   const int first=native->controlIndex("filter_1_filter_input"),second=native->controlIndex("filter_2_filter_input");
   native->set(parallel,1);waitNative();
   check(native->getBool(parallel)==1&&native->getBool(f1f2)==0&&native->getBool(f2f1)==0,"PARALLEL lights alone");
   native->set(f1f2,1);waitNative();
   check(native->getBool(f1f2)==1&&native->getBool(parallel)==0&&native->getBool(second)==1&&native->getBool(first)==0,"F1 > F2 sets the engine and lights alone");
   check(native->getBool(filterOn1)==1&&native->getBool(filterOn2)==1,"a chain mode switches both filters on");
   native->set(filterOn2,0);waitNative();
   check(native->getBool(parallel)==1&&native->getBool(f1f2)==0,"with FILTER 2 off the page shows PARALLEL, as the engine plays");
   native->set(f1f2,1);waitNative();
   check(native->getBool(filterOn2)==1&&native->getBool(f1f2)==1&&native->getBool(parallel)==0,"choosing F1 > F2 again switches FILTER 2 back on");
   native->set(f2f1,1);waitNative();
   check(native->getBool(f2f1)==1&&native->getBool(f1f2)==0&&native->getBool(first)==1&&native->getBool(second)==0,"F2 > F1 sets the other engine switch");
   native->set(f2f1,0);waitNative();
   check(native->getBool(f2f1)==1,"tapping the lit chain mode keeps it lit");
   native->set(parallel,1);waitNative();
   check(native->getBool(parallel)==1&&native->getBool(first)==0&&native->getBool(second)==0&&native->getBool(f1f2)==0&&native->getBool(f2f1)==0,"PARALLEL clears both chain switches");
   native->set(parallel,0);waitNative();
   check(native->getBool(parallel)==1,"tapping the lit PARALLEL mode keeps it lit");}
  dispatch(effMainsChanged,0,0);dispatch(effClose);
 }
 return failures?1:0;
}
