#include <iostream>
#include <fstream>
#include <sstream>
#include <map>
#include <string>
#include <vector>
using namespace std;

struct Obj { string type, color = "white"; double pos[3] = {0,0,0}; };

int main() {
    map<string, Obj> objs;
    ifstream f("game.txt");
    string line;
    while (getline(f, line)) {
        istringstream ss(line);
        vector<string> p; string w;
        while (ss >> w) p.push_back(w);
        if (p.empty()) continue;
        if (p[0] == "make" && p.size() >= 3) objs[p[1]].type = p[2];
        else if (p[0] == "move" && p.size() >= 5 && objs.count(p[1]))
            for (int i = 0; i < 3; i++) objs[p[1]].pos[i] += stod(p[i+2]);
        else if (p[0] == "color" && p.size() >= 3 && objs.count(p[1]))
            objs[p[1]].color = p[2];
        else cout << "unknown: " << line << "\n";
    }
    ofstream out("scene.json");
    out << "{";
    bool first = true;
    for (auto& [name, o] : objs) {
        if (!first) out << ",";
        first = false;
        out << "\"" << name << "\":{\"type\":\"" << o.type
            << "\",\"color\":\"" << o.color << "\",\"pos\":["
            << o.pos[0] << "," << o.pos[1] << "," << o.pos[2] << "]}";
    }
    out << "}";
}
