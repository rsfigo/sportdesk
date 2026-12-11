#include "lay_data.h"
#include <map>
#include <math.h>
#include <stdio.h>
#include <string.h>

static std::map<std::string, LayVal> store;
static uint32_t gver = 1;

const LayVal *lay_get(const char *key) {
  auto it = store.find(key);
  return it == store.end() ? nullptr : &it->second;
}

uint32_t lay_data_version() { return gver; }

void lay_each(void (*fn)(const std::string &key, const LayVal &v, void *ctx), void *ctx) {
  for (auto &kv : store) fn(kv.first, kv.second, ctx);
}

// nur bei echter Aenderung die Version erhoehen (Widgets zeichnen dann neu)
static void put(const char *key, LayVal &&nv) {
  auto it = store.find(key);
  if (it != store.end()) {
    LayVal &o = it->second;
    if (o.type == nv.type && o.num == nv.num && o.num2 == nv.num2 && o.text == nv.text && o.text2 == nv.text2 &&
        o.img == nv.img && o.series == nv.series) return;
    nv.ver = o.ver + 1;
    o = std::move(nv);
  } else {
    nv.ver = 1;
    store.emplace(key, std::move(nv));
  }
  gver++;
}

void lay_set_num(const char *key, double v, const std::string &text, const std::string &text2, double num2) {
  LayVal x;
  x.type = LT_NUM;
  x.num = v;
  x.num2 = num2;
  x.text = text;
  x.text2 = text2;
  put(key, std::move(x));
}

void lay_set_pct(const char *key, double pct, const std::string &text2, double num2) {
  LayVal x;
  x.type = LT_PCT;
  x.num = pct < 0 ? 0 : pct > 100 ? 100 : pct;
  x.num2 = num2;
  x.text = lay_fmt(pct, pct < 10 && pct != floor(pct) ? 1 : 0) + " %";
  x.text2 = text2;
  put(key, std::move(x));
}

void lay_set_text(const char *key, const std::string &t, const std::string &t2) {
  LayVal x;
  x.type = LT_TEXT;
  x.text = t;
  x.text2 = t2;
  put(key, std::move(x));
}

void lay_set_bool(const char *key, bool b, const std::string &text) {
  LayVal x;
  x.type = LT_BOOL;
  x.num = b ? 1 : 0;
  x.text = text;
  put(key, std::move(x));
}

void lay_set_series(const char *key, const float *v, int n, const std::string &text) {
  LayVal x;
  x.type = LT_SERIES;
  x.series.assign(v, v + n);
  x.text = text;
  if (n) x.num = v[n - 1];
  put(key, std::move(x));
}

void lay_set_image(const char *key, uint32_t id, const std::string &text, const std::string &text2) {
  LayVal x;
  x.type = LT_IMAGE;
  x.img = id;
  x.text = text;
  x.text2 = text2;
  put(key, std::move(x));
}

void lay_unset(const char *key) {
  if (store.erase(key)) gver++;
}

void lay_unset_prefix(const char *prefix) {
  size_t n = strlen(prefix);
  for (auto it = store.begin(); it != store.end();) {
    if (!it->first.compare(0, n, prefix)) { it = store.erase(it); gver++; }
    else ++it;
  }
}

std::string lay_grouped(uint64_t n) {
  char raw[24];
  snprintf(raw, sizeof raw, "%llu", (unsigned long long)n);
  std::string out;
  int len = strlen(raw);
  for (int i = 0; i < len; i++) {
    if (i && (len - i) % 3 == 0) out += '.';
    out += raw[i];
  }
  return out;
}

std::string lay_fmt(double v, int decimals) {
  char b[32];
  snprintf(b, sizeof b, "%.*f", decimals, v);
  for (char *p = b; *p; p++) if (*p == '.') *p = ',';
  return b;
}

std::string lay_duration(int64_t s) {
  if (s < 0) s = 0;
  char b[32];
  if (s < 60) snprintf(b, sizeof b, "%d s", (int)s);
  else if (s < 3600) snprintf(b, sizeof b, "%d min", (int)(s / 60));
  else if (s < 86400) snprintf(b, sizeof b, "%d h %02d min", (int)(s / 3600), (int)(s % 3600 / 60));
  else snprintf(b, sizeof b, "%d T %d h", (int)(s / 86400), (int)(s % 86400 / 3600));
  return b;
}

std::string lay_rate(double bps) {
  if (bps < 1000) return lay_fmt(bps, 0) + " B/s";
  if (bps < 1e6) return lay_fmt(bps / 1e3, bps < 1e4 ? 1 : 0) + " KB/s";
  return lay_fmt(bps / 1e6, bps < 1e7 ? 1 : 0) + " MB/s";
}
