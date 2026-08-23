#pragma once

#include <algorithm>
#include <cctype>
#include <cstdint>
#include <fstream>
#include <sstream>
#include <stdexcept>
#include <string>
#include <unordered_map>
#include <vector>

namespace inventorymanager::config {

// Deliberately small YAML subset: nested maps via indentation, scalar values,
// and inline lists [a, b, c]. This keeps v1 dependency-free and deterministic.
class Config {
    std::unordered_map<std::string,std::string> values_;
    static std::string Trim(std::string s) {
        auto not_space=[](unsigned char c){return !std::isspace(c);};
        s.erase(s.begin(),std::find_if(s.begin(),s.end(),not_space));
        s.erase(std::find_if(s.rbegin(),s.rend(),not_space).base(),s.end());
        if(s.size()>=2 && ((s.front()=='"'&&s.back()=='"')||(s.front()=='\''&&s.back()=='\''))) s=s.substr(1,s.size()-2);
        return s;
    }
public:
    static Config FromYamlFile(const std::string& path) {
        std::ifstream in(path); if(!in) throw std::runtime_error("cannot open config: "+path);
        Config cfg; std::vector<std::pair<int,std::string>> stack; std::string line;
        while(std::getline(in,line)) {
            auto hash=line.find('#'); if(hash!=std::string::npos) line=line.substr(0,hash);
            if(Trim(line).empty()) continue;
            int indent=0; while(indent<(int)line.size() && line[indent]==' ') ++indent;
            std::string text=Trim(line); auto colon=text.find(':');
            if(colon==std::string::npos) throw std::runtime_error("invalid YAML line: "+text);
            std::string key=Trim(text.substr(0,colon)), value=Trim(text.substr(colon+1));
            while(!stack.empty() && stack.back().first>=indent) stack.pop_back();
            std::string full; for(auto& p:stack){if(!full.empty())full+='.';full+=p.second;} if(!full.empty())full+='.';full+=key;
            if(value.empty()) stack.push_back({indent,key}); else cfg.values_[full]=value;
        }
        return cfg;
    }
    [[nodiscard]] bool Has(const std::string& key) const { return values_.count(key)!=0; }
    [[nodiscard]] std::string GetString(const std::string& key,const std::string& fallback="") const {auto it=values_.find(key);return it==values_.end()?fallback:it->second;}
    [[nodiscard]] int GetInt(const std::string& key,int fallback=0) const {auto s=GetString(key);return s.empty()?fallback:std::stoi(s);}
    [[nodiscard]] uint64_t GetUInt64(const std::string& key,uint64_t fallback=0) const {auto s=GetString(key);return s.empty()?fallback:std::stoull(s);}
    [[nodiscard]] double GetDouble(const std::string& key,double fallback=0) const {auto s=GetString(key);return s.empty()?fallback:std::stod(s);}
    [[nodiscard]] bool GetBool(const std::string& key,bool fallback=false) const {auto s=GetString(key);std::transform(s.begin(),s.end(),s.begin(),[](unsigned char c){return std::tolower(c);});if(s.empty())return fallback;return s=="true"||s=="yes"||s=="1";}
    [[nodiscard]] std::vector<std::string> GetList(const std::string& key) const {std::string s=GetString(key);if(s.size()>=2&&s.front()=='['&&s.back()==']')s=s.substr(1,s.size()-2);std::vector<std::string> out;std::stringstream ss(s);std::string part;while(std::getline(ss,part,',')){part=Trim(part);if(!part.empty())out.push_back(part);}return out;}
};

} // namespace inventorymanager::config
