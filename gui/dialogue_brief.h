#pragma once
#include <string>
#include <string_view>

namespace dialogue_brief {
// Version 1 limits count Unicode scalar values after line-ending normalization
// and outer whitespace trimming, just as the local writer does.
inline constexpr size_t premiseLimit=2000;
inline constexpr size_t notesLimit=1600;
inline constexpr size_t editorBuffer=16384; // do not clip a plausible pasted brief at the quota
inline constexpr std::wstring_view marker=L"Editing direction (optional):";
inline constexpr std::wstring_view spaces=
    L" \t\r\n\v\f\x001c\x001d\x001e\x001f\x0085\x00a0\x1680\x2000\x2001\x2002\x2003"
    L"\x2004\x2005\x2006\x2007\x2008\x2009\x200a\x2028\x2029\x202f\x205f\x3000";
inline std::wstring_view trimmed(std::wstring_view text){
    const auto first=text.find_first_not_of(spaces);
    return first==std::wstring_view::npos?std::wstring_view{}:text.substr(first,text.find_last_not_of(spaces)-first+1);
}
inline std::wstring normalize(std::wstring_view text){
    std::wstring out;out.reserve(text.size());
    for(size_t i=0;i<text.size();++i){
        if(text[i]==L'\r'){out+=L'\n';if(i+1<text.size()&&text[i+1]==L'\n')++i;}
        else out+=text[i];
    }
    const auto body=trimmed(out);
    if(body.size()==out.size())return out;
    return std::wstring(body);
}
inline wchar_t lower_ascii(wchar_t c){return c>=L'A'&&c<=L'Z'?wchar_t(c+L'a'-L'A'):c;}
inline bool begins_marker(std::wstring_view line){
    if(line.size()<marker.size())return false;
    for(size_t i=0;i<marker.size();++i)if(lower_ascii(line[i])!=lower_ascii(marker[i]))return false;
    return true;
}
struct Sections {
    std::wstring_view premise,notes;
    bool explicitNotes=false;
};
inline Sections split(std::wstring_view normalized){
    for(size_t from=0;from<normalized.size();){
        const auto end=normalized.find(L'\n',from);
        const auto line=normalized.substr(from,end==std::wstring_view::npos?end:end-from);
        const auto first=line.find_first_not_of(spaces);
        if(first!=std::wstring_view::npos&&begins_marker(line.substr(first)))
            return {trimmed(normalized.substr(0,from)),trimmed(normalized.substr(from+first+marker.size())),true};
        if(end==std::wstring_view::npos)break;
        from=end+1;
    }
    return {trimmed(normalized),{},false};
}
struct Text { size_t count=0;bool valid=true; };
inline Text measure(std::wstring_view text){
    Text out;
    for(size_t i=0;i<text.size();++i){
        const auto c=text[i];++out.count;
        if((c<32&&c!=L'\n'&&c!=L'\t')||c==127)out.valid=false;
        if(c>=0xd800&&c<=0xdbff){
            if(i+1<text.size()&&text[i+1]>=0xdc00&&text[i+1]<=0xdfff)++i;
            else out.valid=false;
        }else if(c>=0xdc00&&c<=0xdfff)out.valid=false;
    }
    return out;
}
enum class Issue{none,empty,premiseLong,notesLong,badText};
struct Submission {
    std::wstring authored,premise,direction;
    size_t briefCount=0,noteCount=0;
    bool explicitNotes=false;
    Issue issue=Issue::empty;
    bool ready()const{return issue==Issue::none;}
};
inline Submission prepare(std::wstring_view text,std::wstring_view optionalDefault={}){
    Submission out;out.authored=normalize(text);
    const auto sections=split(out.authored);
    const auto brief=measure(sections.premise);
    out.explicitNotes=sections.explicitNotes;
    const auto note=measure(sections.explicitNotes?sections.notes:optionalDefault);
    out.briefCount=brief.count;out.noteCount=note.count;
    if(!measure(out.authored).valid||!note.valid)out.issue=Issue::badText;
    else if(!brief.count)out.issue=Issue::empty;
    else if(brief.count>premiseLimit)out.issue=Issue::premiseLong;
    else if(note.count>notesLimit)out.issue=Issue::notesLong;
    else {
        out.issue=Issue::none;
        out.premise=sections.premise;
        out.direction=sections.explicitNotes?sections.notes:optionalDefault;
    }
    return out;
}
inline const wchar_t* problem(Issue issue){
    switch(issue){
    case Issue::empty:return L"Enter a scene hint first. A few words are enough.";
    case Issue::premiseLong:return L"Shorten the scene brief to 2,000 characters. Editing notes are counted separately.";
    case Issue::notesLong:return L"Shorten the editing notes to 1,600 characters.";
    case Issue::badText:return L"The brief contains unsupported text. Paste plain text and try again.";
    default:return L"";
    }
}
}

