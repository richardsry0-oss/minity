// ZyoSlash+  -  Minity's own scripting language.
//
//   Call Health = 100                         local variable
//   Call B = CreateObject[Part]               make an object      (Part, Sphere)
//   B.Parent = World                          put it in the game
//   Call Block = World:GameFindChild("Block") find an object
//   CallFunction Print("hi")                  run a function once
//   Recipe Add(a, b) ... Answer a + b ... End   a reusable routine with inputs and a result
//   Count i From 1 To 5 ... End                a counted loop
//   LoopWhile ready ... End                    a condition loop
//   GameGetFunction:LoopOne ... End           runs once when PLAY starts
//   GameGetFunction:Loop ... End              runs every frame
//   GameGetFunction:Touched ... End           runs when the player touches a block (Hit)
//   GameGetFunction:Anything ... End          your own function: CallFunction Anything
//   ControlTablescript                        a script that only holds shared data
//   GetTable = ControlTablescript             any script can read / write that shared table
#include "engine.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <memory>
#include <string>
#include <vector>

namespace {

struct ZErr { int line; std::string msg; };

static std::string lower(std::string s) {
  for (char& c : s) c = (char)tolower((unsigned char)c);
  return s;
}

static std::string fmtNum(double n) {
  char b[40];
  if (fabs(n - floor(n)) < 1e-9 && fabs(n) < 1e15) snprintf(b, sizeof b, "%.0f", n);
  else snprintf(b, sizeof b, "%g", n);
  return b;
}

// ------------------------------------------------------------ values
struct Value {
  enum T { NIL, NUM, STR, BOOL, OBJ, PLAYER, WORLD, TABLE } t = NIL;
  double n = 0;
  std::string s;
  bool b = false;
  int idx = -1;
};
static Value vNum(double n) { Value v; v.t = Value::NUM; v.n = n; return v; }
static Value vStr(const std::string& s) { Value v; v.t = Value::STR; v.s = s; return v; }
static Value vBool(bool b) { Value v; v.t = Value::BOOL; v.b = b; return v; }
static Value vObj(int i) { Value v; v.t = Value::OBJ; v.idx = i; return v; }
static Value vKind(Value::T t) { Value v; v.t = t; return v; }
static bool truthy(const Value& v) { return !(v.t == Value::NIL || (v.t == Value::BOOL && !v.b)); }

static const char* typeName(const Value& v) {
  switch (v.t) {
    case Value::NIL: return "nil";
    case Value::NUM: return "a number";
    case Value::STR: return "text";
    case Value::BOOL: return "true/false";
    case Value::OBJ: return "an object";
    case Value::PLAYER: return "Player";
    case Value::WORLD: return "World";
    default: return "a table";
  }
}

// ------------------------------------------------------------ lexer
struct Tok { enum K { NUM, STR, ID, SYM, NL, END } k = END; std::string s; double n = 0; int line = 1; };

static std::vector<Tok> lex(const std::string& src) {
  std::vector<Tok> out;
  int line = 1;
  size_t i = 0, n = src.size();
  auto push = [&](Tok::K k, const std::string& s, double num = 0) {
    Tok t; t.k = k; t.s = s; t.n = num; t.line = line; out.push_back(t);
  };
  while (i < n) {
    char c = src[i];
    if (c == '\n') { push(Tok::NL, "end of line"); line++; i++; continue; }
    if (c == ' ' || c == '\t' || c == '\r') { i++; continue; }
    if (c == '-' && i + 1 < n && src[i + 1] == '-') { while (i < n && src[i] != '\n') i++; continue; }  // -- comment
    if (isdigit((unsigned char)c)) {
      size_t j = i;
      while (j < n && isdigit((unsigned char)src[j])) j++;
      if (j + 1 < n && src[j] == '.' && isdigit((unsigned char)src[j + 1])) {
        j++;
        while (j < n && isdigit((unsigned char)src[j])) j++;
      }
      push(Tok::NUM, src.substr(i, j - i), strtod(src.substr(i, j - i).c_str(), nullptr));
      i = j;
      continue;
    }
    if (c == '"') {
      std::string s;
      i++;
      bool closed = false;
      while (i < n) {
        if (src[i] == '"') { closed = true; i++; break; }
        if (src[i] == '\n') break;
        if (src[i] == '\\' && i + 1 < n) {
          i++;
          s += src[i] == 'n' ? '\n' : src[i];
        } else s += src[i];
        i++;
      }
      if (!closed) throw ZErr{line, "text is missing its closing quote"};
      push(Tok::STR, s);
      continue;
    }
    if (isalpha((unsigned char)c) || c == '_') {
      size_t j = i;
      while (j < n && (isalnum((unsigned char)src[j]) || src[j] == '_')) j++;
      push(Tok::ID, src.substr(i, j - i));
      i = j;
      continue;
    }
    if (i + 1 < n) {
      std::string two = src.substr(i, 2);
      if (two == "==" || two == "~=" || two == "!=" || two == "<=" || two == ">=" || two == "..") {
        push(Tok::SYM, two); i += 2; continue;
      }
    }
    if (strchr("=<>+-*/%()[],.:", c)) { push(Tok::SYM, std::string(1, c)); i++; continue; }
    throw ZErr{line, std::string("I don't understand the character '") + c + "'"};
  }
  push(Tok::END, "end of script");
  return out;
}

// ------------------------------------------------------------ syntax tree
struct Expr;
struct Stmt;
using EP = std::shared_ptr<Expr>;
using SP = std::shared_ptr<Stmt>;

struct Expr {
  enum K { NUM, STR, BOOL, NIL, VAR, PROP, CALL, METHOD, BIN, UN, CREATE } k = NIL;
  double n = 0;
  std::string s;
  EP l, r;
  std::vector<EP> args;
  int line = 0;
};

struct Stmt {
  enum K { DECL, ASSIGN, CALLFN, IF, REPEAT, LOOPWHILE, COUNT, RETURN, EXPR } k = EXPR;
  int line = 0;
  std::string name;
  EP target, e;
  std::vector<EP> args;
  std::vector<EP> conds;                  // IF: one per branch, null = Else
  std::vector<std::vector<SP>> blocks;
  std::vector<SP> body;                   // REPEAT
};

struct ZScript {
  std::string file;
  bool isTable = false, dead = false;
  int kind = 0;                      // 0 plain script, 1 ServerScript, 2 ClientScript
  std::vector<SP> top;
  struct FunctionDef { std::vector<std::string> params; std::vector<SP> body; };
  std::map<std::string, FunctionDef> funcs;       // lowercase name -> routine or event
  std::map<std::string, Value> vars;
};

// ------------------------------------------------------------ parser
struct Parser {
  std::vector<Tok> t;
  size_t p = 0;

  const Tok& cur() const { return t[p]; }
  std::string near() const { return std::string(" (found '") + cur().s + "')"; }
  [[noreturn]] void fail(const std::string& m) const { throw ZErr{cur().line, m}; }
  bool isSym(const char* s) const { return cur().k == Tok::SYM && cur().s == s; }
  bool isKw(const char* kw) const { return cur().k == Tok::ID && lower(cur().s) == kw; }
  void expectSym(const char* s) {
    if (!isSym(s)) fail(std::string("expected '") + s + "'" + near());
    p++;
  }
  void skipNL() { while (cur().k == Tok::NL) p++; }
  static bool reserved(const std::string& w) {
    static const char* R[] = {"call", "callfunction", "gamegetfunction", "end", "if", "then", "else", "elseif",
                              "repeat", "return", "recipe", "answer", "loopwhile", "count", "from", "to", "and", "or", "not"};
    for (const char* r : R) if (w == r) return true;
    return false;
  }

  EP mk(Expr::K k, int line) { EP e = std::make_shared<Expr>(); e->k = k; e->line = line; return e; }

  std::vector<EP> argList() {            // after '(' ... up to and including ')'
    std::vector<EP> a;
    if (!isSym(")")) {
      for (;;) {
        a.push_back(expr());
        if (isSym(",")) { p++; continue; }
        break;
      }
    }
    expectSym(")");
    return a;
  }

  EP primary() {
    const Tok tk = cur();
    if (tk.k == Tok::NUM) { p++; EP e = mk(Expr::NUM, tk.line); e->n = tk.n; return e; }
    if (tk.k == Tok::STR) { p++; EP e = mk(Expr::STR, tk.line); e->s = tk.s; return e; }
    if (isSym("(")) { p++; EP e = expr(); expectSym(")"); return e; }
    if (tk.k == Tok::ID) {
      std::string w = lower(tk.s);
      if (w == "true" || w == "false") { p++; EP e = mk(Expr::BOOL, tk.line); e->n = (w == "true"); return e; }
      if (w == "nil") { p++; return mk(Expr::NIL, tk.line); }
      if (w == "createobject") {
        p++;
        expectSym("[");
        if (cur().k != Tok::ID) fail("expected an object type, like CreateObject[Part]");
        EP e = mk(Expr::CREATE, tk.line);
        e->s = cur().s;
        p++;
        expectSym("]");
        return e;
      }
      if (reserved(w)) fail("'" + tk.s + "' can't be used here");
      p++;
      if (isSym("(")) {
        p++;
        EP e = mk(Expr::CALL, tk.line);
        e->s = tk.s;
        e->args = argList();
        return e;
      }
      EP e = mk(Expr::VAR, tk.line);
      e->s = tk.s;
      return e;
    }
    fail("expected a value" + near());
  }

  EP postfix() {
    EP e = primary();
    for (;;) {
      if (isSym(".")) {
        p++;
        if (cur().k != Tok::ID) fail("expected a name after '.'");
        EP n = mk(Expr::PROP, cur().line);
        n->l = e; n->s = cur().s;
        p++;
        e = n;
      } else if (isSym(":")) {
        p++;
        if (cur().k != Tok::ID) fail("expected a function name after ':'");
        EP n = mk(Expr::METHOD, cur().line);
        n->l = e; n->s = cur().s;
        p++;
        expectSym("(");
        n->args = argList();
        e = n;
      } else break;
    }
    return e;
  }

  EP unary() {
    if (isKw("not")) { int ln = cur().line; p++; EP e = mk(Expr::UN, ln); e->s = "not"; e->l = unary(); return e; }
    if (isSym("-")) { int ln = cur().line; p++; EP e = mk(Expr::UN, ln); e->s = "-"; e->l = unary(); return e; }
    return postfix();
  }
  EP bin(EP l, const std::string& op, EP r, int ln) {
    EP e = mk(Expr::BIN, ln); e->s = op; e->l = l; e->r = r; return e;
  }
  EP mulE() {
    EP l = unary();
    while (isSym("*") || isSym("/") || isSym("%")) { std::string o = cur().s; int ln = cur().line; p++; l = bin(l, o, unary(), ln); }
    return l;
  }
  EP addE() {
    EP l = mulE();
    while (isSym("+") || isSym("-")) { std::string o = cur().s; int ln = cur().line; p++; l = bin(l, o, mulE(), ln); }
    return l;
  }
  EP catE() {
    EP l = addE();
    while (isSym("..")) { int ln = cur().line; p++; l = bin(l, "..", addE(), ln); }
    return l;
  }
  EP cmpE() {
    EP l = catE();
    while (isSym("==") || isSym("~=") || isSym("!=") || isSym("<") || isSym(">") || isSym("<=") || isSym(">=")) {
      std::string o = cur().s; int ln = cur().line; p++;
      if (o == "!=") o = "~=";
      l = bin(l, o, catE(), ln);
    }
    return l;
  }
  EP andE() {
    EP l = cmpE();
    while (isKw("and")) { int ln = cur().line; p++; l = bin(l, "and", cmpE(), ln); }
    return l;
  }
  EP expr() {
    EP l = andE();
    while (isKw("or")) { int ln = cur().line; p++; l = bin(l, "or", andE(), ln); }
    return l;
  }

  std::vector<SP> block() {
    std::vector<SP> b;
    for (;;) {
      skipNL();
      if (cur().k == Tok::END || isKw("end") || isKw("else") || isKw("elseif")) break;
      b.push_back(stmt());
    }
    return b;
  }

  void expectEnd() {
    if (!isKw("end")) fail("this block is missing its End");
    p++;
  }

  SP stmt() {
    SP s = std::make_shared<Stmt>();
    s->line = cur().line;
    if (isKw("call")) {
      p++;
      if (cur().k != Tok::ID || reserved(lower(cur().s))) fail("expected a name after Call");
      s->name = cur().s;
      p++;
      expectSym("=");
      s->e = expr();
      s->k = Stmt::DECL;
    } else if (isKw("callfunction")) {
      p++;
      if (cur().k != Tok::ID) fail("expected a function name after CallFunction");
      s->name = cur().s;
      p++;
      if (isSym("(")) { p++; s->args = argList(); }
      s->k = Stmt::CALLFN;
    } else if (isKw("if")) {
      p++;
      EP c = expr();
      if (isKw("then")) p++;
      for (;;) {
        s->conds.push_back(c);
        s->blocks.push_back(block());
        if (isKw("elseif")) { p++; c = expr(); if (isKw("then")) p++; continue; }
        if (isKw("else")) { p++; s->conds.push_back(nullptr); s->blocks.push_back(block()); }
        break;
      }
      expectEnd();
      s->k = Stmt::IF;
    } else if (isKw("repeat")) {
      p++;
      s->e = expr();
      s->body = block();
      expectEnd();
      s->k = Stmt::REPEAT;
    } else if (isKw("loopwhile")) {
      p++;
      s->e = expr();
      s->body = block();
      expectEnd();
      s->k = Stmt::LOOPWHILE;
    } else if (isKw("count")) {
      p++;
      if (cur().k != Tok::ID) fail("Count needs a counter name, like Count i From 1 To 5");
      s->name = cur().s; p++;
      if (!isKw("from")) fail("Count needs From before its first number");
      p++; s->args.push_back(expr());
      if (!isKw("to")) fail("Count needs To before its last number");
      p++; s->args.push_back(expr());
      s->body = block();
      expectEnd();
      s->k = Stmt::COUNT;
    } else if (isKw("return") || isKw("answer")) {
      p++;
      if (cur().k != Tok::NL && cur().k != Tok::END) s->e = expr();
      s->k = Stmt::RETURN;
    } else {
      EP e = postfix();
      if (isSym("=")) {
        if (e->k != Expr::VAR && e->k != Expr::PROP) fail("you can only set a variable or a property");
        p++;
        s->target = e;
        s->e = expr();
        s->k = Stmt::ASSIGN;
      } else {
        if (e->k != Expr::CALL && e->k != Expr::METHOD) fail("this line does nothing. Use Call to make a variable, or CallFunction to run something");
        s->e = e;
        s->k = Stmt::EXPR;
      }
    }
    if (!(cur().k == Tok::NL || cur().k == Tok::END)) fail("unexpected" + near());
    return s;
  }

  void program(ZScript& z) {
    skipNL();
    if (cur().k == Tok::ID && (t[p + 1].k == Tok::NL || t[p + 1].k == Tok::END)) {   // first line says what kind of script this is
      std::string w = lower(cur().s);
      if (w == "controltablescript") { z.isTable = true; p++; }      // only holds shared data
      else if (w == "serverscript") { z.kind = 1; p++; }             // the world and its rules
      else if (w == "clientscript") { z.kind = 2; p++; }             // what the player sees and does
    }
    for (;;) {
      skipNL();
      if (cur().k == Tok::END) break;
      if (isKw("gamegetfunction")) {
        p++;
        expectSym(":");
        if (cur().k != Tok::ID) fail("expected a name after GameGetFunction:");
        std::string name = lower(cur().s);
        p++;
        if (cur().k != Tok::NL) fail("put the code on the next line" + near());
        std::vector<SP> body = block();
        expectEnd();
        z.funcs[name] = ZScript::FunctionDef{{}, body};
      } else if (isKw("recipe")) {
        p++;
        if (cur().k != Tok::ID) fail("Recipe needs a name");
        std::string name = lower(cur().s); p++;
        expectSym("(");
        std::vector<std::string> params;
        if (!isSym(")")) {
          for (;;) {
            if (cur().k != Tok::ID || reserved(lower(cur().s))) fail("Recipe parameters need simple names");
            std::string param = cur().s;
            for (const std::string& old : params) if (old == param) fail("Recipe parameter names must be unique");
            params.push_back(param); p++;
            if (!isSym(",")) break;
            p++;
          }
        }
        expectSym(")");
        if (cur().k != Tok::NL) fail("put the Recipe body on the next line" + near());
        std::vector<SP> body = block();
        expectEnd();
        z.funcs[name] = ZScript::FunctionDef{params, body};
      } else {
        z.top.push_back(stmt());
      }
    }
  }
};

// ------------------------------------------------------------ interpreter state
struct Ctx {
  Scene* sc = nullptr;
  Camera* cam = nullptr;
  Player* pl = nullptr;
  std::string* msg = nullptr;
  double time = 0, dt = 0;
  int hit = -1;
  int hover = -1;                 // block under the finger / mouse pointer
  Value evName, evValue;          // the event being delivered (OnServerEvent / OnClientEvent)
};

struct PendingEvent { bool toServer; std::string name; Value value; };
static std::vector<PendingEvent> g_events;

static std::vector<ZScript> g_scripts;
static std::map<std::string, Value> g_table;      // the ControlTablescript
static std::vector<std::string> g_errors;
static Ctx C;
static int g_steps = 0, g_depth = 0;

struct Env {
  ZScript* z;
  std::map<std::string, Value>* loc;   // function locals (null at top level)
  bool table;                          // running a ControlTablescript
  bool returned = false;
  Value returnValue;
};

static std::map<std::string, Value>& scriptVars(Env& e) { return e.table ? g_table : e.z->vars; }

static Obj& objAt(int idx, int line) {
  if (!C.sc || idx < 0 || idx >= (int)C.sc->objs.size()) throw ZErr{line, "that object doesn't exist anymore"};
  return C.sc->objs[idx];
}

static std::string toStr(const Value& v) {
  switch (v.t) {
    case Value::NIL: return "nil";
    case Value::NUM: return fmtNum(v.n);
    case Value::STR: return v.s;
    case Value::BOOL: return v.b ? "true" : "false";
    case Value::OBJ:
      if (C.sc && v.idx >= 0 && v.idx < (int)C.sc->objs.size()) return C.sc->objs[v.idx].name;
      return "object";
    case Value::PLAYER: return "Player";
    case Value::WORLD: return "World";
    default: return "ControlTablescript";
  }
}

static bool equals(const Value& a, const Value& b) {
  if (a.t != b.t) return false;
  switch (a.t) {
    case Value::NIL: return true;
    case Value::NUM: return a.n == b.n;
    case Value::STR: return a.s == b.s;
    case Value::BOOL: return a.b == b.b;
    case Value::OBJ: return a.idx == b.idx;
    default: return true;
  }
}

static std::string hexColor(const float* c) {
  char b[16];
  snprintf(b, sizeof b, "#%02x%02x%02x", (int)(c[0] * 255 + 0.5f), (int)(c[1] * 255 + 0.5f), (int)(c[2] * 255 + 0.5f));
  return b;
}

static double needNum(const Value& v, int line, const char* what) {
  if (v.t != Value::NUM) throw ZErr{line, std::string(what) + " needs a number, but got " + typeName(v)};
  return v.n;
}

// ------------------------------------------------------------ properties
static Value getProp(const Value& o, const std::string& nameRaw, int line) {
  std::string name = lower(nameRaw);
  if (o.t == Value::TABLE) {
    auto it = g_table.find(nameRaw);
    return it == g_table.end() ? Value() : it->second;
  }
  if (o.t == Value::PLAYER) {
    if (!C.cam || !C.sc) throw ZErr{line, "the game isn't running"};
    if (name == "x") return vNum(C.cam->x);
    if (name == "y") return vNum(C.cam->y - 1.6);
    if (name == "z") return vNum(C.cam->z);
    if (name == "speed") return vNum(C.sc->player.speed);
    if (name == "jumppower") return vNum(C.sc->player.jump);
    if (name == "color") return vStr(hexColor(C.sc->player.col));
    if (name == "model") { static const char* M[3] = {"Capsule", "Block", "Egg"}; return vStr(M[C.sc->player.model % 3]); }
    if (name == "name") return vStr("Player");
    throw ZErr{line, "Player has no property '" + nameRaw + "'"};
  }
  if (o.t == Value::WORLD) {
    if (name == "name") return vStr("World");
    if (name == "count") {
      int n = 0;
      for (const Obj& b : C.sc->objs) if (b.parented) n++;
      return vNum(n);
    }
    throw ZErr{line, "World has no property '" + nameRaw + "'"};
  }
  if (o.t == Value::OBJ) {
    Obj& b = objAt(o.idx, line);
    if (name == "name") return vStr(b.name);
    if (name == "parent") return b.parented ? vKind(Value::WORLD) : Value();
    if (name == "x") return vNum(b.pos[0]);
    if (name == "y") return vNum(b.pos[1]);
    if (name == "z") return vNum(b.pos[2]);
    if (name == "sizex") return vNum(b.scl[0]);
    if (name == "sizey") return vNum(b.scl[1]);
    if (name == "sizez") return vNum(b.scl[2]);
    if (name == "color") return vStr(hexColor(b.col));
    if (name == "rotation") return vNum(b.rot);
    if (name == "visible") return vBool(b.visible);
    if (name == "shape") return vStr(b.type == "sphere" ? "Sphere" : "Part");
    if (name == "touching") return vBool(b.touching);
    throw ZErr{line, "objects have no property '" + nameRaw + "' (try Name, X, Y, Z, SizeX, Color, Rotation, Visible, Parent)"};
  }
  throw ZErr{line, std::string("can't read '") + nameRaw + "' from " + typeName(o)};
}

static void setProp(const Value& o, const std::string& nameRaw, const Value& v, int line) {
  std::string name = lower(nameRaw);
  if (o.t == Value::TABLE) { g_table[nameRaw] = v; return; }
  if (o.t == Value::PLAYER) {
    if (!C.cam || !C.sc) throw ZErr{line, "the game isn't running"};
    if (name == "x") C.cam->x = (float)needNum(v, line, "Player.X");
    else if (name == "y") C.cam->y = (float)needNum(v, line, "Player.Y") + 1.6f;
    else if (name == "z") C.cam->z = (float)needNum(v, line, "Player.Z");
    else if (name == "speed") C.sc->player.speed = (float)needNum(v, line, "Player.Speed");
    else if (name == "jumppower") C.sc->player.jump = (float)needNum(v, line, "Player.JumpPower");
    else if (name == "color") { if (v.t != Value::STR) throw ZErr{line, "Color needs text like \"red\" or \"#ff8800\""}; parseColor(v.s, C.sc->player.col); }
    else if (name == "model") {
      std::string m = lower(toStr(v));
      C.sc->player.model = m == "block" ? 1 : (m == "egg" ? 2 : 0);
    } else throw ZErr{line, "Player has no property '" + nameRaw + "' you can set"};
    return;
  }
  if (o.t == Value::OBJ) {
    Obj& b = objAt(o.idx, line);
    if (name == "name") b.name = toStr(v);
    else if (name == "parent") {
      if (v.t == Value::WORLD) { b.parented = true; for (int i = 0; i < 3; i++) b.base[i] = b.pos[i]; }
      else if (v.t == Value::NIL) b.parented = false;
      else throw ZErr{line, "Parent must be World (or nil to remove it)"};
    }
    else if (name == "x") b.pos[0] = (float)needNum(v, line, "X");
    else if (name == "y") b.pos[1] = (float)needNum(v, line, "Y");
    else if (name == "z") b.pos[2] = (float)needNum(v, line, "Z");
    else if (name == "sizex") b.scl[0] = std::max(0.05f, (float)needNum(v, line, "SizeX"));
    else if (name == "sizey") b.scl[1] = std::max(0.05f, (float)needNum(v, line, "SizeY"));
    else if (name == "sizez") b.scl[2] = std::max(0.05f, (float)needNum(v, line, "SizeZ"));
    else if (name == "color") { if (v.t != Value::STR) throw ZErr{line, "Color needs text like \"red\" or \"#ff8800\""}; parseColor(v.s, b.col); }
    else if (name == "rotation") b.rot = (float)needNum(v, line, "Rotation");
    else if (name == "visible") b.visible = truthy(v);
    else if (name == "shape") { std::string s = lower(toStr(v)); b.type = (s == "sphere" || s == "ball") ? "sphere" : "cube"; }
    else throw ZErr{line, "objects have no property '" + nameRaw + "' you can set"};
    return;
  }
  throw ZErr{line, std::string("can't set '") + nameRaw + "' on " + typeName(o)};
}

// ------------------------------------------------------------ evaluation
static Value eval(const EP& e, Env& env);
static Value runFunc(ZScript& z, const ZScript::FunctionDef& fn, const std::vector<Value>& args, int line);

static bool lookupVar(Env& env, const std::string& name, Value& out) {
  if (env.loc) { auto it = env.loc->find(name); if (it != env.loc->end()) { out = it->second; return true; } }
  auto& sv = scriptVars(env);
  auto it = sv.find(name);
  if (it != sv.end()) { out = it->second; return true; }
  if (name == "Player") { out = vKind(Value::PLAYER); return true; }
  if (name == "World") { out = vKind(Value::WORLD); return true; }
  if (name == "ControlTablescript") { out = vKind(Value::TABLE); return true; }
  if (name == "Time") { out = vNum(C.time); return true; }
  if (name == "DeltaTime") { out = vNum(C.dt); return true; }
  if (name == "PI") { out = vNum(3.14159265358979); return true; }
  if (name == "Hit") { out = C.hit >= 0 ? vObj(C.hit) : Value(); return true; }
  if (name == "Hover") { out = C.hover >= 0 ? vObj(C.hover) : Value(); return true; }
  if (name == "LocalPlayer") { out = vKind(Value::PLAYER); return true; }
  if (name == "EventName") { out = C.evName; return true; }
  if (name == "EventValue") { out = C.evValue; return true; }
  return false;
}

static void setVar(Env& env, const std::string& name, const Value& v, bool declare) {
  if (declare) { (env.loc ? *env.loc : scriptVars(env))[name] = v; return; }
  if (env.loc) { auto it = env.loc->find(name); if (it != env.loc->end()) { it->second = v; return; } }
  scriptVars(env)[name] = v;
}

static void say(const std::vector<Value>& a) {
  std::string t;
  for (size_t i = 0; i < a.size(); i++) t += (i ? " " : "") + toStr(a[i]);
  if (C.msg) *C.msg = t;
}

static double rnd() { return rand() / (double)RAND_MAX; }

static Value callMethod(const Value& o, const std::string& nameRaw, const std::vector<Value>& a, int line) {
  std::string name = lower(nameRaw);
  auto num = [&](size_t i) { if (i >= a.size()) throw ZErr{line, nameRaw + " needs more values"}; return needNum(a[i], line, nameRaw.c_str()); };
  if (o.t == Value::WORLD) {
    if (name == "gamefindchild") {
      if (a.empty()) throw ZErr{line, "GameFindChild needs a name, like World:GameFindChild(\"Block\")"};
      std::string want = toStr(a[0]);
      for (size_t i = 0; i < C.sc->objs.size(); i++)
        if (C.sc->objs[i].parented && C.sc->objs[i].name == want) return vObj((int)i);
      return Value();
    }
    throw ZErr{line, "World has no function '" + nameRaw + "' (try GameFindChild)"};
  }
  if (o.t == Value::PLAYER) {
    if (name == "teleport") {
      C.cam->x = (float)num(0); C.cam->y = (float)num(1) + 1.6f; C.cam->z = (float)num(2);
      C.pl->vy = 0;
      return Value();
    }
    if (name == "respawn") {
      C.cam->x = C.sc->player.spawn[0]; C.cam->y = C.sc->player.spawn[1] + 1.6f; C.cam->z = C.sc->player.spawn[2];
      C.pl->vy = 0;
      return Value();
    }
    if (name == "bounce") { C.pl->vy = (float)num(0); C.pl->ground = false; return Value(); }
    throw ZErr{line, "Player has no function '" + nameRaw + "' (try Teleport, Respawn, Bounce)"};
  }
  if (o.t == Value::OBJ) {
    Obj& b = objAt(o.idx, line);
    if (name == "destroy") { b.parented = false; b.touching = false; return Value(); }
    if (name == "clone") {
      Obj c = b;
      c.parented = false;
      C.sc->objs.push_back(c);
      return vObj((int)C.sc->objs.size() - 1);
    }
    if (name == "moveto") { b.pos[0] = (float)num(0); b.pos[1] = (float)num(1); b.pos[2] = (float)num(2); return Value(); }
    if (name == "setsize") {
      b.scl[0] = std::max(0.05f, (float)num(0)); b.scl[1] = std::max(0.05f, (float)num(1)); b.scl[2] = std::max(0.05f, (float)num(2));
      return Value();
    }
    throw ZErr{line, "objects have no function '" + nameRaw + "' (try Destroy, Clone, MoveTo, SetSize)"};
  }
  throw ZErr{line, std::string("can't call '") + nameRaw + "' on " + typeName(o)};
}

static Value callNamed(const std::string& nameRaw, const std::vector<Value>& a, Env& env, int line) {
  std::string name = lower(nameRaw);
  auto it = env.z->funcs.find(name);
  if (it != env.z->funcs.end()) {
    if (a.size() != it->second.params.size())
      throw ZErr{line, nameRaw + " needs " + std::to_string(it->second.params.size()) + " values"};
    return runFunc(*env.z, it->second, a, line);
  }
  auto num = [&](size_t i) { if (i >= a.size()) throw ZErr{line, nameRaw + " needs more values"}; return needNum(a[i], line, nameRaw.c_str()); };
  if (name == "print" || name == "message") { say(a); return Value(); }
  if (name == "fireserver" || name == "fireclient") {   // ClientScript <-> ServerScript messages
    if (a.empty()) throw ZErr{line, nameRaw + " needs an event name, like " + nameRaw + "(\"Paint\", Hit.Name)"};
    PendingEvent ev;
    ev.toServer = (name == "fireserver");
    ev.name = toStr(a[0]);
    if (a.size() > 1) ev.value = a[1];
    g_events.push_back(ev);
    return Value();
  }
  if (name == "random") { double lo = a.size() >= 2 ? num(0) : 0, hi = a.size() >= 2 ? num(1) : (a.empty() ? 1 : num(0)); return vNum(lo + (hi - lo) * rnd()); }
  if (name == "randomint") { int lo = (int)num(0), hi = (int)num(1); if (hi < lo) std::swap(lo, hi); return vNum(lo + (int)(rnd() * (hi - lo + 1 - 1e-9))); }
  if (name == "sin") return vNum(sin(num(0) * 3.14159265358979 / 180));   // degrees
  if (name == "cos") return vNum(cos(num(0) * 3.14159265358979 / 180));
  if (name == "abs") return vNum(fabs(num(0)));
  if (name == "floor") return vNum(floor(num(0)));
  if (name == "ceil") return vNum(ceil(num(0)));
  if (name == "round") return vNum(floor(num(0) + 0.5));
  if (name == "sqrt") return vNum(sqrt(std::max(0.0, num(0))));
  if (name == "min") return vNum(std::min(num(0), num(1)));
  if (name == "max") return vNum(std::max(num(0), num(1)));
  if (name == "clamp") return vNum(std::min(num(2), std::max(num(1), num(0))));
  if (name == "tostring") return vStr(a.empty() ? "nil" : toStr(a[0]));
  if (name == "tonumber") return vNum(a.empty() ? 0 : strtod(toStr(a[0]).c_str(), nullptr));
  if (name == "distance") {
    auto pos = [&](const Value& v, double* p) {
      if (v.t == Value::OBJ) { Obj& b = objAt(v.idx, line); for (int i = 0; i < 3; i++) p[i] = b.pos[i]; }
      else if (v.t == Value::PLAYER) { p[0] = C.cam->x; p[1] = C.cam->y - 1.6; p[2] = C.cam->z; }
      else throw ZErr{line, "Distance needs two objects (or Player)"};
    };
    if (a.size() < 2) throw ZErr{line, "Distance needs two objects"};
    double p1[3], p2[3];
    pos(a[0], p1); pos(a[1], p2);
    return vNum(sqrt((p1[0] - p2[0]) * (p1[0] - p2[0]) + (p1[1] - p2[1]) * (p1[1] - p2[1]) + (p1[2] - p2[2]) * (p1[2] - p2[2])));
  }
  throw ZErr{line, "I don't know a function called '" + nameRaw + "'"};
}

static Value eval(const EP& e, Env& env) {
  switch (e->k) {
    case Expr::NUM: return vNum(e->n);
    case Expr::STR: return vStr(e->s);
    case Expr::BOOL: return vBool(e->n != 0);
    case Expr::NIL: return Value();
    case Expr::VAR: {
      Value v;
      if (!lookupVar(env, e->s, v)) throw ZErr{e->line, "'" + e->s + "' doesn't exist yet. Make it first with: Call " + e->s + " = ..."};
      return v;
    }
    case Expr::PROP: return getProp(eval(e->l, env), e->s, e->line);
    case Expr::CREATE: {
      std::string t = lower(e->s);
      Obj o;
      o.name = (t == "sphere" || t == "ball") ? "Sphere" : "Part";
      if (t == "sphere" || t == "ball") o.type = "sphere";
      else if (t == "part") o.type = "cube";
      else throw ZErr{e->line, "I don't know the object type '" + e->s + "' (use Part or Sphere)"};
      o.parented = false;   // invisible until:  Thing.Parent = World
      C.sc->objs.push_back(o);
      return vObj((int)C.sc->objs.size() - 1);
    }
    case Expr::CALL: case Expr::METHOD: {
      Value self;
      if (e->k == Expr::METHOD) self = eval(e->l, env);
      std::vector<Value> a;
      for (const EP& x : e->args) a.push_back(eval(x, env));
      return e->k == Expr::METHOD ? callMethod(self, e->s, a, e->line) : callNamed(e->s, a, env, e->line);
    }
    case Expr::UN: {
      Value v = eval(e->l, env);
      if (e->s == "not") return vBool(!truthy(v));
      return vNum(-needNum(v, e->line, "minus"));
    }
    case Expr::BIN: {
      const std::string& op = e->s;
      if (op == "and") { Value l = eval(e->l, env); return truthy(l) ? eval(e->r, env) : l; }
      if (op == "or") { Value l = eval(e->l, env); return truthy(l) ? l : eval(e->r, env); }
      Value l = eval(e->l, env), r = eval(e->r, env);
      if (op == "==") return vBool(equals(l, r));
      if (op == "~=") return vBool(!equals(l, r));
      if (op == "..") return vStr(toStr(l) + toStr(r));
      if (op == "<" || op == ">" || op == "<=" || op == ">=") {
        int c;
        if (l.t == Value::NUM && r.t == Value::NUM) c = l.n < r.n ? -1 : (l.n > r.n ? 1 : 0);
        else if (l.t == Value::STR && r.t == Value::STR) c = l.s.compare(r.s);
        else throw ZErr{e->line, std::string("can't compare ") + typeName(l) + " with " + typeName(r)};
        return vBool(op == "<" ? c < 0 : op == ">" ? c > 0 : op == "<=" ? c <= 0 : c >= 0);
      }
      if (op == "+" && (l.t == Value::STR || r.t == Value::STR)) return vStr(toStr(l) + toStr(r));
      double a = needNum(l, e->line, op.c_str()), b = needNum(r, e->line, op.c_str());
      if (op == "+") return vNum(a + b);
      if (op == "-") return vNum(a - b);
      if (op == "*") return vNum(a * b);
      if (op == "/") { if (b == 0) throw ZErr{e->line, "can't divide by zero"}; return vNum(a / b); }
      if (b == 0) throw ZErr{e->line, "can't divide by zero"};
      return vNum(fmod(a, b));
    }
  }
  return Value();
}

enum Flow { F_NORMAL, F_RETURN };
static Flow execBlock(const std::vector<SP>& b, Env& env);

static Flow exec(const SP& s, Env& env) {
  if (++g_steps > 200000) throw ZErr{s->line, "this script runs too long (an endless Repeat?)"};
  switch (s->k) {
    case Stmt::DECL: setVar(env, s->name, eval(s->e, env), true); break;
    case Stmt::ASSIGN: {
      Value v = eval(s->e, env);
      if (s->target->k == Expr::VAR) setVar(env, s->target->s, v, false);
      else setProp(eval(s->target->l, env), s->target->s, v, s->line);
      break;
    }
    case Stmt::CALLFN: {
      std::vector<Value> a;
      for (const EP& x : s->args) a.push_back(eval(x, env));
      callNamed(s->name, a, env, s->line);
      break;
    }
    case Stmt::EXPR: eval(s->e, env); break;
    case Stmt::IF:
      for (size_t i = 0; i < s->conds.size(); i++)
        if (!s->conds[i] || truthy(eval(s->conds[i], env))) return execBlock(s->blocks[i], env);
      break;
    case Stmt::REPEAT: {
      int n = (int)std::min(100000.0, needNum(eval(s->e, env), s->line, "Repeat"));
      for (int i = 0; i < n; i++) if (execBlock(s->body, env) == F_RETURN) return F_RETURN;
      break;
    }
    case Stmt::LOOPWHILE:
      while (truthy(eval(s->e, env))) {
        if (++g_steps > 200000) throw ZErr{s->line, "LoopWhile ran too long. Check that its condition can become false."};
        if (execBlock(s->body, env) == F_RETURN) return F_RETURN;
      }
      break;
    case Stmt::COUNT: {
      double first = needNum(eval(s->args[0], env), s->line, "Count From");
      double last = needNum(eval(s->args[1], env), s->line, "Count To");
      double step = first <= last ? 1.0 : -1.0;
      for (double i = first; step > 0 ? i <= last : i >= last; i += step) {
        if (++g_steps > 200000) throw ZErr{s->line, "Count ran too long"};
        setVar(env, s->name, vNum(i), true);
        if (execBlock(s->body, env) == F_RETURN) return F_RETURN;
      }
      break;
    }
    case Stmt::RETURN:
      env.returnValue = s->e ? eval(s->e, env) : Value();
      env.returned = true;
      return F_RETURN;
  }
  return F_NORMAL;
}

static Flow execBlock(const std::vector<SP>& b, Env& env) {
  for (const SP& s : b) if (exec(s, env) == F_RETURN) return F_RETURN;
  return F_NORMAL;
}

static Value runFunc(ZScript& z, const ZScript::FunctionDef& fn, const std::vector<Value>& args, int line) {
  if (++g_depth > 40) { g_depth--; throw ZErr{line, "functions call each other too deeply"}; }
  std::map<std::string, Value> locals;
  Env env{&z, &locals, z.isTable};
  for (size_t i = 0; i < fn.params.size(); i++) locals[fn.params[i]] = args[i];
  try { execBlock(fn.body, env); } catch (...) { g_depth--; throw; }
  g_depth--;
  return env.returnValue;
}

static void report(const ZScript& z, const ZErr& e) {
  g_errors.push_back("ZYO " + z.file + " line " + std::to_string(e.line) + "\n" + e.msg);
}

// run something for one script, catching its errors (a script that errors stops)
template <class F> static void guarded(ZScript& z, F f) {
  g_steps = 0; g_depth = 0;
  try { f(); } catch (const ZErr& e) { report(z, e); z.dead = true; }
}

static void setCtx(Scene& sc, Camera& cam, Player& pl, std::string* msg, double time, double dt) {
  C.sc = &sc; C.cam = &cam; C.pl = &pl; C.msg = msg; C.time = time; C.dt = dt;
}

// deliver FireServer / FireClient messages after the running function has finished
static void drainEvents() {
  int guard = 0;
  while (!g_events.empty() && guard++ < 100) {
    PendingEvent ev = g_events.front();
    g_events.erase(g_events.begin());
    C.evName = vStr(ev.name);
    C.evValue = ev.value;
    const char* fn = ev.toServer ? "onserverevent" : "onclientevent";
    for (ZScript& z : g_scripts) {
      bool right = ev.toServer ? (z.kind == 0 || z.kind == 1) : (z.kind == 0 || z.kind == 2);
      auto it = z.funcs.find(fn);
      if (z.dead || z.isTable || !right || it == z.funcs.end()) continue;
      guarded(z, [&] { runFunc(z, it->second, {}, 0); });
    }
  }
  g_events.clear();
  C.evName = Value();
  C.evValue = Value();
}

// run one named GameGetFunction in every script that has it, with Hit = the block involved
static void dispatch(const char* fn, int hit) {
  C.hit = hit;
  for (ZScript& z : g_scripts) {
    auto it = z.funcs.find(fn);
    if (z.dead || z.isTable || it == z.funcs.end()) continue;
    guarded(z, [&] { runFunc(z, it->second, {}, 0); });
  }
  C.hit = -1;
  drainEvents();
}

}  // namespace

// ------------------------------------------------------------ public API
void zyoClear() { g_scripts.clear(); g_table.clear(); g_errors.clear(); }

void zyoFail(const std::string& file, const std::string& why) {
  g_errors.push_back("ZYO " + file + "\n" + why);
}

void zyoAdd(const std::string& file, const std::string& text) {
  ZScript z;
  z.file = file;
  try {
    Parser ps;
    ps.t = lex(text);
    ps.program(z);
    g_scripts.push_back(z);
  } catch (const ZErr& e) {
    g_errors.push_back("ZYO " + file + " line " + std::to_string(e.line) + "\n" + e.msg);
  }
}

// PLAY started: shared tables first, then every script's top-level lines, then LoopOne
void zyoStart(Scene& sc, Camera& cam, Player& pl, std::string* msg) {
  setCtx(sc, cam, pl, msg, 0, 0);
  C.hit = -1;
  g_table.clear();
  for (ZScript& z : g_scripts) { z.vars.clear(); z.dead = false; }
  for (int pass = 0; pass < 2; pass++)
    for (ZScript& z : g_scripts) {
      if (z.dead || z.isTable != (pass == 0)) continue;
      guarded(z, [&] {
        Env env{&z, nullptr, z.isTable};
        execBlock(z.top, env);
      });
    }
  for (ZScript& z : g_scripts) {
    auto it = z.funcs.find("loopone");
    if (z.dead || z.isTable || it == z.funcs.end()) continue;
    guarded(z, [&] { runFunc(z, it->second, {}, 0); });
  }
  drainEvents();
}

void zyoLoop(Scene& sc, Camera& cam, Player& pl, float time, float dt, std::string* msg) {
  setCtx(sc, cam, pl, msg, time, dt);
  C.hit = -1;
  for (ZScript& z : g_scripts) {
    auto it = z.funcs.find("loop");
    if (z.dead || z.isTable || it == z.funcs.end()) continue;
    guarded(z, [&] { runFunc(z, it->second, {}, 0); });
  }
  drainEvents();
}

void zyoTouched(Scene& sc, Camera& cam, Player& pl, int objIdx, std::string* msg) {
  setCtx(sc, cam, pl, msg, C.time, C.dt);
  dispatch("touched", objIdx);
}

// Clicked / Hover / LeftMouseClicked ...  (fn is the lowercase function name)
void zyoInput(Scene& sc, Camera& cam, Player& pl, const char* fn, int objIdx, std::string* msg) {
  setCtx(sc, cam, pl, msg, C.time, C.dt);
  dispatch(fn, objIdx);
}

void zyoSetHover(int idx) { C.hover = idx; }

std::string zyoPeekError() { return g_errors.empty() ? "" : g_errors.front(); }

std::string zyoTakeError() {
  if (g_errors.empty()) return "";
  std::string e = g_errors.front();
  g_errors.erase(g_errors.begin());
  return e;
}
