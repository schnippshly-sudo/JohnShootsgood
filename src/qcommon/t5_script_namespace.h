#pragma once

#include <cctype>
#include <string>
#include <string_view>
#include <vector>
#include <unordered_set>
#include <functional>

namespace T5NativeScript
{
    inline thread_local unsigned compileDepth=0;
    inline thread_local bool selectFxPrecache=false;
    inline constexpr const char *fxPrecacheEntry="precache_createfx_fx";
    struct CompileScope
    {
        bool previous;
        explicit CompileScope(bool precache=false) : previous(selectFxPrecache) { ++compileDepth; selectFxPrecache=precache; }
        ~CompileScope() { selectFxPrecache=previous; --compileDepth; }
    };
    inline constexpr std::string_view prefix="t5_native/";
    inline bool IsNative(std::string_view path) { return path.starts_with(prefix); }

    struct Token { std::string text; size_t begin,end; };
    inline std::vector<Token> Tokens(std::string_view source)
    {
        std::vector<Token> result;
        for(size_t i=0;i<source.size();)
        {
            const size_t start=i;
            if(std::isspace(static_cast<unsigned char>(source[i]))) { ++i; continue; }
            if(source.substr(i,2)=="//") { i=source.find('\n',i+2); if(i==source.npos) break; continue; }
            if(source.substr(i,2)=="/*") { i=source.find("*/",i+2); if(i==source.npos) break; i+=2; continue; }
            if(source[i]=='"')
            {
                ++i;
                while(i<source.size()) { if(source[i]=='\\' && i+1<source.size()) { i+=2; continue; } if(source[i++]=='"') break; }
                result.push_back({"\"\"",start,i}); continue;
            }
            if(std::isalpha(static_cast<unsigned char>(source[i])) || source[i]=='_')
            {
                ++i;
                while(i<source.size() && (std::isalnum(static_cast<unsigned char>(source[i])) || source[i]=='_')) ++i;
            }
            else ++i;
            std::string word(source.substr(start,i-start));
            for(char &c:word) c=static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
            result.push_back({std::move(word),start,i});
        }
        return result;
    }

    // Compile the requested authored entry and its local dependencies. Other
    // exports remain available through the normal, unsliced native load path.
    inline bool SelectFunction(std::string &source,std::string_view entry,size_t &removed)
    {
        struct Function { std::string name; size_t begin,end,first,last; };
        const auto t=Tokens(source);
        std::vector<Function> functions;
        int depth=0;
        for(size_t i=0;i<t.size();++i)
        {
            if(t[i].text=="{") { ++depth; continue; }
            if(t[i].text=="}") { if(--depth<0) return false; continue; }
            if(depth || i+1>=t.size() || t[i+1].text!="(") continue;
            size_t j=i+2; int parens=1;
            while(j<t.size() && parens) { if(t[j].text=="(") ++parens; else if(t[j].text==")") --parens; ++j; }
            if(parens || j>=t.size() || t[j].text!="{") continue;
            const size_t first=j+1; int braces=1; ++j;
            while(j<t.size() && braces) { if(t[j].text=="{") ++braces; else if(t[j].text=="}") --braces; ++j; }
            if(braces) return false;
            functions.push_back({t[i].text,t[i].begin,t[j-1].end,first,j-1});
            i=j-1;
        }
        if(depth) return false;
        std::unordered_set<std::string> required{std::string(entry)};
        std::unordered_set<std::string> processed;
        for(bool changed=true;changed;)
        {
            changed=false;
            for(const auto &f:functions) if(required.contains(f.name) && processed.insert(f.name).second)
            {
                changed=true;
                for(size_t n=f.first;n<f.last;++n)
                {
                    if(n+1<f.last && t[n].text=="[" && t[n+1].text=="[") return false;
                    for(const auto &other:functions) if(t[n].text==other.name) required.insert(other.name);
                }
            }
        }
        if(!processed.contains(std::string(entry))) return false;
        removed=0;
        for(auto it=functions.rbegin();it!=functions.rend();++it) if(!required.contains(it->name))
        { source.erase(it->begin,it->end-it->begin); ++removed; }
        // The compiler requires a tree only for animation literals. An entry
        // without any '%' tokens cannot reference one, so it needs no tree.
        const auto selected=Tokens(source);
        bool hasAnimation=false;
        for(const auto &token:selected) if(token.text=="%") hasAnimation=true;
        if(!hasAnimation)
        {
            for(size_t i=selected.size();i-->1;)
                if(selected[i-1].text=="#" && selected[i].text=="using_animtree")
                {
                    size_t end=i+1; while(end<selected.size() && selected[end].text!=";") ++end;
                    if(end==selected.size()) return false;
                    source.erase(selected[i-1].begin,selected[end].end-selected[i-1].begin);
                }
        }
        return true;
    }

    // An include supplies names, not executable initialization. Avoid compiling
    // an unused import only after checking its complete import graph. Dynamic
    // calls or top-level assignments keep the original include intact.
    inline size_t RemoveUnusedImports(std::string &source,
        const std::function<bool(const std::string&,std::string&)> &read)
    {
        auto imports=[](std::string_view s,const std::vector<Token> &t) {
            std::vector<Token> result;
            for(size_t i=0;i+2<t.size();++i) if(t[i].text=="#" && t[i+1].text=="include")
            {
                size_t j=i+2; while(j<t.size() && t[j].text!=";") ++j;
                if(j<t.size()) result.push_back({std::string(s.substr(t[i+1].end,t[j].begin-t[i+1].end)),t[i].begin,t[j].end});
            }
            return result;
        };
        const auto tokens=Tokens(source);
        const auto direct=imports(source,tokens);
        std::unordered_set<std::string> used;
        for(const auto &t:tokens) used.insert(t.text);
        for(size_t i=1;i<tokens.size();++i) if(tokens[i-1].text=="[" && tokens[i].text=="[") return 0;
        size_t removed=0;
        for(auto it=direct.rbegin();it!=direct.rend();++it)
        {
            std::unordered_set<std::string> visited;
            bool needed=false;
            std::function<void(std::string)> visit=[&](std::string paths) {
                size_t begin=0;
                while(begin<paths.size() && !needed)
                {
                    size_t end=paths.find(',',begin); if(end==paths.npos) end=paths.size();
                    std::string path=paths.substr(begin,end-begin); begin=end+1;
                    while(!path.empty() && std::isspace(static_cast<unsigned char>(path.front()))) path.erase(0,1);
                    while(!path.empty() && std::isspace(static_cast<unsigned char>(path.back()))) path.pop_back();
                    for(char &c:path) { if(c=='\\') c='/'; else c=static_cast<char>(std::tolower(static_cast<unsigned char>(c))); }
                    if(path.empty() || visited.size()>=64) { needed=true; break; }
                    if(!visited.insert(path).second) continue;
                    std::string body; if(!read(path+".gsc",body)) { needed=true; break; }
                    auto ts=Tokens(body); int depth=0;
                    for(size_t n=0;n<ts.size();++n)
                    {
                        if(ts[n].text=="{") { ++depth; continue; }
                        if(ts[n].text=="}") { --depth; continue; }
                        if(depth==0 && ts[n].text=="=") { needed=true; break; }
                        if(depth==0 && n+1<ts.size() && ts[n+1].text=="(" && used.contains(ts[n].text))
                        { needed=true; break; }
                    }
                    if(depth!=0) needed=true;
                    if(!needed) for(const auto &inc:imports(body,ts)) visit(inc.text);
                }
            };
            visit(it->text);
            if(!needed) { source.erase(it->begin,it->end-it->begin); ++removed; }
        }
        return removed;
    }

    // Keep native includes and qualified calls in a separate compiler namespace.
    // Strings and comments are copied unchanged. Native builtins with a
    // different argument representation are dispatched through adapters.
    inline std::string NamespaceSource(std::string_view source)
    {
        std::string out;
        bool include=false;
        for(size_t i=0;i<source.size();)
        {
            const size_t start=i;
            if(source[i]=='#' && i+1<source.size() && source[i+1]=='"')
            {
                i+=2;
                while(i<source.size())
                {
                    if(source[i]=='\\' && i+1<source.size()) { i+=2; continue; }
                    if(source[i++]=='"') break;
                }
                out.append("t5hash("); out.append(source.substr(start+1,i-start-1)); out.push_back(')');
            }
            else if(source[i]=='"')
            {
                ++i;
                while(i<source.size())
                {
                    if(source[i]=='\\' && i+1<source.size()) { i+=2; continue; }
                    if(source[i++]=='"') break;
                }
                out.append(source.substr(start,i-start));
            }
            else if(source.substr(i,2)=="//")
            {
                i=source.find('\n',i+2); if(i==source.npos) i=source.size();
                out.append(source.substr(start,i-start));
            }
            else if(source.substr(i,2)=="/*")
            {
                i=source.find("*/",i+2); i=i==source.npos?source.size():i+2;
                out.append(source.substr(start,i-start));
            }
            else if(std::isalnum(static_cast<unsigned char>(source[i])) || source[i]=='_')
            {
                while(i<source.size() && (std::isalnum(static_cast<unsigned char>(source[i])) ||
                      source[i]=='_' || source[i]=='/' || source[i]=='\\')) ++i;
                const auto word=source.substr(start,i-start);
                size_t next=i; while(next<source.size() && std::isspace(static_cast<unsigned char>(source[next]))) ++next;
                const bool qualified=word.find_first_of("/\\")!=word.npos && source.substr(next,2)=="::";
                if(include || qualified) { out.append("t5_native\\"); include=false; }
                std::string lower(word);
                for(char &c:lower) c=static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
                if(next<source.size() && source[next]=='(' &&
                   (lower=="loadfx" || lower=="getdvar" || lower=="getdvarint" || lower=="getdvarfloat" || lower=="setdvar"))
                { out.append("t5"); out.append(lower); }
                else out.append(word);
                if(word=="include" && start && source[start-1]=='#') include=true;
            }
            else out.push_back(source[i++]);
        }
        return out;
    }
}
