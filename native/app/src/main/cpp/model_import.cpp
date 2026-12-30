#include "engine.h"
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <sstream>

namespace {
struct P { float x, y, z; };
static bool readAll(const std::string& path, std::string& s) {
  std::ifstream f(path, std::ios::binary);
  if (!f) return false;
  f.seekg(0, std::ios::end); auto n = f.tellg();
  if (n <= 0 || n > 16 * 1024 * 1024) return false;
  s.resize((size_t)n); f.seekg(0); return (bool)f.read(&s[0], (std::streamsize)n);
}
static bool parseObj(const std::string& text, std::vector<P>& p, std::vector<uint32_t>& ix, std::string& err) {
  std::istringstream in(text); std::string line;
  while (std::getline(in, line)) {
    std::istringstream row(line); std::string tag; row >> tag;
    if (tag == "v") { P v{}; if (row >> v.x >> v.y >> v.z) p.push_back(v); }
    else if (tag == "f") {
      std::vector<uint32_t> face; std::string tok;
      while (row >> tok) {
        if (!tok.empty() && tok[0] == '#') break;
        size_t slash = tok.find('/'); std::string a = tok.substr(0, slash);
        if (a.empty()) continue;
        long k = std::strtol(a.c_str(), nullptr, 10);
        long at = k > 0 ? k - 1 : (long)p.size() + k;
        if (at < 0 || at >= (long)p.size()) { err = "OBJ face index out of range"; return false; }
        face.push_back((uint32_t)at);
      }
      for (size_t j = 1; j + 1 < face.size(); ++j) { ix.push_back(face[0]); ix.push_back(face[j]); ix.push_back(face[j+1]); }
    }
  }
  if (p.empty() || ix.empty()) { err = "OBJ has no triangle faces"; return false; }
  return true;
}
static bool arrayField(const std::string& s, const char* field, std::vector<double>& out) {
  std::string key = std::string(field) + ":"; size_t at = s.find(key);
  if (at == std::string::npos) return false;
  at = s.find("a:", at + key.size()); if (at == std::string::npos) return false; at += 2;
  size_t end = s.find('}', at); if (end == std::string::npos) return false;
  const char* cur = s.c_str() + at; const char* lim = s.c_str() + end;
  while (cur < lim) { while (cur < lim && !(std::isdigit((unsigned char)*cur) || *cur=='-' || *cur=='+' || *cur=='.')) ++cur; if (cur >= lim) break; char* next=nullptr; double x=std::strtod(cur,&next); if (next==cur) { ++cur; continue; } out.push_back(x); cur=next; }
  return !out.empty();
}
static bool parseFbx(const std::string& text, std::vector<P>& p, std::vector<uint32_t>& ix, std::string& err) {
  if (text.find("Kaydara FBX Binary") != std::string::npos) { err = "Binary FBX is not supported; export as ASCII FBX or OBJ"; return false; }
  std::vector<double> v, faces;
  if (!arrayField(text, "Vertices", v) || !arrayField(text, "PolygonVertexIndex", faces) || v.size()%3) { err = "Unsupported or invalid ASCII FBX"; return false; }
  for (size_t i=0;i<v.size();i+=3) p.push_back({(float)v[i],(float)v[i+1],(float)v[i+2]});
  std::vector<uint32_t> face;
  for (double d : faces) {
    long raw=(long)d; bool last=raw<0; long k=last ? -raw-1 : raw;
    if (k<0 || k>=(long)p.size()) { err="FBX polygon index out of range"; return false; }
    face.push_back((uint32_t)k);
    if (last) { for(size_t j=1;j+1<face.size();++j){ix.push_back(face[0]);ix.push_back(face[j]);ix.push_back(face[j+1]);} face.clear(); }
  }
  if (ix.empty()) { err="FBX has no triangle faces"; return false; }
  return true;
}
static void put32(std::ofstream& f, uint32_t v) { char b[4]={(char)v,(char)(v>>8),(char)(v>>16),(char)(v>>24)}; f.write(b,4); }
static bool writeGlb(const std::string& path, const std::vector<P>& p, const std::vector<uint32_t>& ix, std::string& err) {
  std::string data; data.reserve(p.size()*12+ix.size()*4);
  auto append32=[&](uint32_t v){data.push_back((char)v);data.push_back((char)(v>>8));data.push_back((char)(v>>16));data.push_back((char)(v>>24));};
  for (auto a:p) for(float x:{a.x,a.y,a.z}) { uint32_t b; std::memcpy(&b,&x,4); append32(b); }
  size_t idxOff=data.size(); for(uint32_t i:ix) append32(i);
  float mn[3]={p[0].x,p[0].y,p[0].z}, mx[3]={mn[0],mn[1],mn[2]};
  for(auto a:p){float q[3]={a.x,a.y,a.z};for(int k=0;k<3;k++){mn[k]=std::min(mn[k],q[k]);mx[k]=std::max(mx[k],q[k]);}}
  std::ostringstream js;
  js << "{\"asset\":{\"version\":\"2.0\"},\"scene\":0,\"scenes\":[{\"nodes\":[0]}],\"nodes\":[{\"mesh\":0}],\"meshes\":[{\"primitives\":[{\"attributes\":{\"POSITION\":0},\"indices\":1}]}],\"buffers\":[{\"byteLength\":"<<data.size()<<"}],\"bufferViews\":[{\"buffer\":0,\"byteOffset\":0,\"byteLength\":"<<idxOff<<",\"target\":34962},{\"buffer\":0,\"byteOffset\":"<<idxOff<<",\"byteLength\":"<<(data.size()-idxOff)<<",\"target\":34963}],\"accessors\":[{\"bufferView\":0,\"componentType\":5126,\"count\":"<<p.size()<<",\"type\":\"VEC3\",\"min\":["<<mn[0]<<","<<mn[1]<<","<<mn[2]<<"],\"max\":["<<mx[0]<<","<<mx[1]<<","<<mx[2]<<"]},{\"bufferView\":1,\"componentType\":5125,\"count\":"<<ix.size()<<",\"type\":\"SCALAR\"}]}";
  std::string json=js.str(); while(json.size()%4)json+=' ';
  while(data.size()%4)data.push_back('\0');
  uint32_t total=(uint32_t)(12+8+json.size()+8+data.size());
  std::ofstream f(path,std::ios::binary); if(!f){err="Could not create converted GLB";return false;}
  put32(f,0x46546c67);put32(f,2);put32(f,total);put32(f,(uint32_t)json.size());put32(f,0x4e4f534a);f.write(json.data(),json.size());put32(f,(uint32_t)data.size());put32(f,0x004e4942);f.write(data.data(),data.size());
  if(!f){err="Could not write converted GLB";return false;} return true;
}
}

bool convertModelToGlb(const std::string& srcPath, const std::string& dstPath, std::string& err) {
  std::string text; if(!readAll(srcPath,text)){err="Could not read model or file exceeds 16 MB";return false;}
  size_t dot=srcPath.rfind('.'); std::string ext=dot==std::string::npos?"":srcPath.substr(dot);
  for(char& c:ext)c=(char)std::tolower((unsigned char)c);
  std::vector<P> p; std::vector<uint32_t> ix;
  bool ok=ext==".obj"?parseObj(text,p,ix,err):ext==".fbx"?parseFbx(text,p,ix,err):false;
  if(!ok){if(err.empty())err="Expected OBJ or ASCII FBX";return false;}
  if(p.size()>1000000 || ix.size()>750000){err="Model is too large (maximum 250,000 triangles)";return false;}
  return writeGlb(dstPath,p,ix,err);
}
