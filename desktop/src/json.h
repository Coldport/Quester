// Small JSON reader for device replies and search results.
#pragma once
#include <cstdlib>
#include <string>
#include <utility>
#include <vector>
struct Json {
  enum T { Null, Bool, Num, Str, Arr, Obj } t = Null;
  double n = 0;
  std::string s;
  std::vector<Json> a;
  std::vector<std::pair<std::string, Json>> o;
  const Json& operator[](const char* k) const { static const Json none; for (auto& e : o) if (e.first == k) return e.second; return none; }
  const Json& at(size_t i) const { static const Json none; return i < a.size() ? a[i] : none; }
  double num(double d = 0) const { return t == Num || t == Bool ? n : t == Str ? atof(s.c_str()) : d; }
  bool yes() const { return n != 0; }
  static Json parse(const std::string& x) { const char *p = x.data(), *e = p + x.size(); return val(p, e, 0); }
 private:
  static void ws(const char*& p, const char* e) { while (p < e && (unsigned char)*p <= 32) p++; }
  static void utf8(std::string& o, unsigned c) {
    if (c < 0x80) o += (char)c;
    else if (c < 0x800) { o += (char)(0xC0 | c >> 6); o += (char)(0x80 | (c & 63)); }
    else if (c < 0x10000) { o += (char)(0xE0 | c >> 12); o += (char)(0x80 | (c >> 6 & 63)); o += (char)(0x80 | (c & 63)); }
    else { o += (char)(0xF0 | c >> 18); o += (char)(0x80 | (c >> 12 & 63)); o += (char)(0x80 | (c >> 6 & 63)); o += (char)(0x80 | (c & 63)); }
  }
  static std::string str(const char*& p, const char* e) {
    std::string o;
    for (p++; p < e && *p != '"'; p++) {
      if (*p != '\\') { o += *p; continue; }
      if (++p >= e) break;
      auto hex = [&] { unsigned v = 0; if (e - p > 4) { v = (unsigned)strtoul(std::string(p + 1, 4).c_str(), nullptr, 16); p += 4; } return v; };
      switch (*p) {
        case 'n': o += '\n'; break; case 't': o += '\t'; break; case 'r': case 'b': case 'f': break;
        case 'u': { unsigned c = hex(); if (c >= 0xD800 && c < 0xDC00 && e - p > 6 && p[1] == '\\' && p[2] == 'u') { p += 2; c = 0x10000 + ((c - 0xD800) << 10) + (hex() - 0xDC00); } utf8(o, c); break; }
        default: o += *p;
      }
    }
    if (p < e) p++;
    return o;
  }
  static Json val(const char*& p, const char* e, int depth) {
    Json j;
    ws(p, e);
    if (p >= e || depth > 40) { p = e; return j; }
    if (*p == '"') { j.t = Str; j.s = str(p, e); }
    else if (*p == '{' || *p == '[') {
      bool obj = *p == '{';
      j.t = obj ? Obj : Arr;
      p++;
      for (;;) {
        ws(p, e);
        if (p >= e) break;
        if (*p == '}' || *p == ']') { p++; break; }
        if (*p == ',') { p++; continue; }
        if (obj) { if (*p != '"') { p = e; break; } std::string k = str(p, e); ws(p, e); if (p < e && *p == ':') p++; j.o.push_back({k, val(p, e, depth + 1)}); }
        else j.a.push_back(val(p, e, depth + 1));
      }
    } else if (*p == 't') { j.t = Bool; j.n = 1; p += e - p < 4 ? e - p : 4; }
    else if (*p == 'f') { j.t = Bool; p += e - p < 5 ? e - p : 5; }
    else if (*p == 'n') p += e - p < 4 ? e - p : 4;
    else { char* q; std::string num(p, (size_t)(e - p < 40 ? e - p : 40)); j.t = Num; j.n = strtod(num.c_str(), &q); size_t k = q - num.c_str(); p = k ? p + k : e; }
    return j;
  }
};
