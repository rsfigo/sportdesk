#pragma once
struct LayDef {
  const char *type, *cat, *name, *icon, *desc, *dtype, *views, *key, *src;
  int w, h, minW, minH;
  const char *opts;
};
extern const LayDef LAY_DEFS[];
extern const int LAY_DEF_COUNT;
const LayDef *lay_def(const char *type);
