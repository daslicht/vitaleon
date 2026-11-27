// SPDX-License-Identifier: GPL-3.0-or-later
// Sample picker (0.3.44, user request). The SAMPLE page showed its sample in a file
// fader: one entry at a time, no overview, and the data wheel turned it as a
// continuous value. It now uses the wavetable picker's view: six rows from
// Content/Samples, every row a focus stop of its own, one wheel click per sample,
// and the entry under the wheel loads at once. The sample engine is one per plugin
// (not one per oscillator), so the rows write sample_select directly and
// loadSelections() loads it on the service thread, the same path the fader took.
inline int Vitaleon::sampleCount()const{return int(assets_[2].size());}
inline int Vitaleon::samplePageCount()const{return std::max(1,(sampleCount()+kSampleRows-1)/kSampleRows);}
inline int Vitaleon::sampleRowAt(int row)const{
    const int page=mpc::clamp(sampleCursor_,0,std::max(0,sampleCount()-1))/kSampleRows;
    return page*kSampleRows+row;
}
inline void Vitaleon::createSampleList(){
    sampleRows_=numParams();
    for(int i=0;i<kSampleRows;++i){auto p=mpc::boolParam(("sample_row_"+std::to_string(i)).c_str(),("Select Sample Row "+std::to_string(i+1)).c_str(),false);p.automatable=false;addParam(p);}
    sampleRowStates_=numParams();for(int i=0;i<kSampleRows;++i)addReadout("sample_row_"+std::to_string(i)+"_state");
    sampleRowNames_=numParams();for(int i=0;i<kSampleRows;++i)addReadout("sample_row_"+std::to_string(i)+"_name");
    sampleRowFolders_=numParams();for(int i=0;i<kSampleRows;++i)addReadout("sample_row_"+std::to_string(i)+"_folder");
    samplePosition_=addReadout("sample_position");
    // Open the list where the loaded sample already is, not at the top.
    sampleCursor_=mpc::clamp(getInt(sampleSelect_),0,std::max(0,sampleCount()-1));
}
// Appended after every other parameter, so no existing slot index moves.
inline void Vitaleon::createSampleStep(){
    // Same reason as Table Step: a plain parameter is turned by 1/100 of its range
    // per click, so a fraction of the cursor would have to be turned back into an
    // entry after every click. The skin gives this one kSampleSteps replacementStrings:
    // the value is the entry and one click is exactly one sample.
    auto s=mpc::intParam("sample_view_step","Sample Step",0,kSampleSteps-1,0);s.automatable=false;sampleViewStep_=addParam(s);
}
inline void Vitaleon::publishSampleList(){
    if(sampleRowStates_<0)return;
    const int count=sampleCount();
    const int cursor=mpc::clamp(sampleCursor_,0,std::max(0,count-1));
    const int selected=mpc::clamp(getInt(sampleSelect_),0,std::max(0,count-1));
    // A fresh value in every readout makes the host ask for its text again.
    static std::atomic<unsigned> serial{0};
    const float marker=float((++serial)%16000000)/16000000;
    for(int p=sampleRowStates_;p<=samplePosition_&&p<numParams();++p)publishNormalised(p,marker);
    for(int row=0;row<kSampleRows;++row){
        const int at=sampleRowAt(row);
        if(at>=count){publishNormalised(sampleRowStates_+row,0);continue;}
        // 1 marks the loaded sample. A tap and a wheel turn both load at once, so the
        // accent and the engine never disagree about which entry is on.
        publishNormalised(sampleRowStates_+row,at==selected?1.0f:0.5f);
    }
}
inline void Vitaleon::showSampleCursor(int entry){
    if(sampleRowStates_<0)return;
    sampleCursor_=mpc::clamp(entry,0,std::max(0,sampleCount()-1));
    if(sampleViewStep_>=0)publish(sampleViewStep_,float(mpc::clamp(sampleCursor_,0,kSampleSteps-1)));
}
// Every cursor control lands here: the step knob and a row tap.
inline bool Vitaleon::sampleChanged(int index,float plain){
    (void)plain;
    if(sampleRows_<0)return false;
    if(index==sampleViewStep_){
        showSampleCursor(getInt(sampleViewStep_));
        if(sampleCount()>0)publishList(sampleSelect_,float(sampleCursor_));
        requestService(false);
        publishSampleList();browserDisplayDirty_.store(true);return true;
    }
    if(index>=sampleRows_&&index<sampleRows_+kSampleRows){
        publish(index,0);
        const int at=sampleRowAt(index-sampleRows_);
        if(at<sampleCount()){
            showSampleCursor(at);
            publishList(sampleSelect_,float(at));
            requestService(false);
        }
        publishSampleList();browserDisplayDirty_.store(true);return true;
    }
    return false;
}
inline bool Vitaleon::formatSampleList(int index,std::string& out){
    if(sampleRowStates_<0)return false;
    const int count=sampleCount();
    const int cursor=mpc::clamp(sampleCursor_,0,std::max(0,count-1));
    if(index>=sampleRowStates_&&index<sampleRowStates_+kSampleRows){
        const int at=sampleRowAt(index-sampleRowStates_);
        out=at<count&&at==cursor?">":"";
        return true;
    }
    if(index>=sampleRowNames_&&index<sampleRowNames_+kSampleRows){
        const int at=sampleRowAt(index-sampleRowNames_);
        if(at<count)out=tableText(assets_[2][size_t(at)].name,31);
        return true;
    }
    if(index>=sampleRowFolders_&&index<sampleRowFolders_+kSampleRows){
        const int at=sampleRowAt(index-sampleRowFolders_);
        if(at<count)out=tableFolder(assets_[2][size_t(at)]);
        return true;
    }
    if(index==sampleViewStep_){
        out=std::to_string(mpc::clamp(cursor,0,std::max(0,count-1))+1)+"/"+std::to_string(count);
        return true;
    }
    if(index==samplePosition_){
        out="Page "+std::to_string(cursor/kSampleRows+1)+"/"+std::to_string(samplePageCount());
        if(count>0)out+="  "+std::to_string(cursor+1)+"/"+std::to_string(count);
        return true;
    }
    return false;
}
