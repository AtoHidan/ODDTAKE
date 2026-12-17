#pragma once
#include "auto_retake.h"

namespace production_auto::preview_availability {
namespace a=oddtake::assets::detail;
using std::wstring;
constexpr a::U64 interactiveDigestBudget=96ull*1024*1024;
constexpr a::U64 maximumSavedClip=1024ull*1024*1024;
struct Check {
    std::vector<int> unavailable;
    bool complete=false;
};
inline Check beforeProduce(retake::Session& review,a::U64 budget=interactiveDigestBudget){
    Check outcome;
    if(review.index.partial||review.index.expectedShots<=0)return outcome;
    for(auto& shot:review.index.shots){
        const bool flagged=review.unavailable.contains(shot.number);
        try{
            const auto path=retake::scopedPath(review.index.project,shot.preview);
            const auto parents=a::pin_chain(path.parent_path());
            const auto file=a::read_file(path,true);
            const auto size=a::length(file);
            if(!size||size>maximumSavedClip)a::fail("The saved preview is empty or unreadable.");
            // Never hash from paint. Stay responsive with unusually large
            // files; the export worker still checks all bytes in every case.
            if(size<=budget){
                budget-=size;
                if(a::digest(file,size)!=shot.previewHash){
                    shot.previewPresent=false;
                    review.unavailable[shot.number]=L"The saved preview changed. Restore the original preview before producing.";
                    outcome.unavailable.push_back(shot.number);
                    continue;
                }
                review.unavailable.erase(shot.number);
            }else if(flagged){
                // Do not treat a known failure as repaired without checking bytes.
                outcome.unavailable.push_back(shot.number);
                continue;
            }
            shot.previewPresent=true;
        }catch(...){
            shot.previewPresent=false;
            review.unavailable[shot.number]=L"The saved preview is missing or unreadable. Restore the preview before producing.";
            outcome.unavailable.push_back(shot.number);
        }
    }
    outcome.complete=outcome.unavailable.empty()&&review.playableCount()==size_t(review.index.expectedShots);
    return outcome;
}
inline wstring blocked(const Check& outcome){
    if(outcome.unavailable.empty())return L"Produce needs all previews to be available. No export started.";
    auto result=outcome.unavailable.size()==1?wstring(L"Preview unavailable for shot "):wstring(L"Previews unavailable for shots ");
    const auto count=(std::min)(size_t{8},outcome.unavailable.size());
    for(size_t i=0;i<count;++i){
        if(i)result+=L", ";
        result+=std::to_wstring(outcome.unavailable[i]);
    }
    if(count<outcome.unavailable.size())result+=L", …";
    return result+L". Restore the saved previews or open another review. No export started.";
}
}

