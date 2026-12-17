#pragma once

// User-created visual direction is inert, bounded metadata. Storage and
// reference approval are owned by the application, not this parser.
#include "../dialogue-assembly/json.h"
#include <algorithm>
#include <string_view>

namespace oddtake::render_settings {
struct CustomStyle {
    std::string id,name,direction;
    bool operator==(const CustomStyle&) const = default;
};
inline constexpr std::string_view custom_prefix="custom-";
inline constexpr size_t custom_name_bytes=96, custom_direction_bytes=1000;

inline bool custom_style_id(std::string_view id) {
    if(!id.starts_with(custom_prefix))return false;
    id.remove_prefix(custom_prefix.size());
    if(id.size()!=36||id=="00000000-0000-0000-0000-000000000000")return false;
    for(size_t i=0;i<id.size();++i) {
        const auto c=id[i];
        if(i==8||i==13||i==18||i==23) {
            if(c!='-')return false;
        }else if(!((c>='0'&&c<='9')||(c>='a'&&c<='f')))return false;
    }
    return true;
}
inline bool bounded_style_text(std::string_view text,size_t max_bytes) {
    if(text.empty()||text.size()>max_bytes)return false;
    bool nonspace=false;
    for(size_t i=0;i<text.size();) {
        auto first=static_cast<unsigned char>(text[i++]);
        unsigned code=first,length=0,min_code=0;
        if(first>=0xc2&&first<=0xdf){length=1;code=first&0x1fu;min_code=0x80;}
        else if(first>=0xe0&&first<=0xef){length=2;code=first&0xfu;min_code=0x800;}
        else if(first>=0xf0&&first<=0xf4){length=3;code=first&0x7u;min_code=0x10000;}
        else if(first>=0x80)return false;
        if(length>text.size()-i)return false;
        while(length--) {
            auto next=static_cast<unsigned char>(text[i++]);
            if((next&0xc0u)!=0x80u)return false;
            code=(code<<6)|(next&0x3fu);
        }
        if(code<min_code||code>0x10ffff||(code>=0xd800&&code<=0xdfff)||code<0x20||
           (code>=0x7f&&code<=0x9f)||(code>=0x200b&&code<=0x200f)||
           (code>=0x2028&&code<=0x202e)||(code>=0x2060&&code<=0x206f)||code==0xfeff)return false;
        if(code!=' '&&code!=0xa0&&code!=0x1680&&!(code>=0x2000&&code<=0x200a)&&
           code!=0x202f&&code!=0x205f&&code!=0x3000)nonspace=true;
    }
    return nonspace;
}
inline void validate_custom_style(const CustomStyle& style) {
    if(!custom_style_id(style.id))throw std::runtime_error("Custom visual style needs a stable custom-UUID (lowercase)");
    if(!bounded_style_text(style.name,custom_name_bytes))
        throw std::runtime_error("Custom visual style name needs plain UTF-8 text up to 96 bytes");
    if(!bounded_style_text(style.direction,custom_direction_bytes))
        throw std::runtime_error("Custom visual style direction needs plain UTF-8 text up to 1000 bytes");
}
inline CustomStyle parse_custom_style(const Json& row) {
    const auto& id=row.get("id"), &name=row.get("name"), &direction=row.get("direction");
    if(row.type!=Json::Type::object||row.object.size()!=3||id.type!=Json::Type::string||
       name.type!=Json::Type::string||direction.type!=Json::Type::string)
        throw std::runtime_error("Custom visual style snapshot must contain exactly id, name and direction");
    CustomStyle style{id.text,name.text,direction.text};
    validate_custom_style(style);
    return style;
}
inline Json custom_style_json(const CustomStyle& style) {
    validate_custom_style(style);
    Json row(Json::Type::object);
    row.object={{"id",Json::string(style.id)},{"name",Json::string(style.name)},{"direction",Json::string(style.direction)}};
    return row;
}
} // namespace oddtake::render_settings
