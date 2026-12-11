import json, re
from fontTools.ttLib import TTFont
from fontTools import subset
import os
ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", "..", ".."))
E = os.path.join(ROOT, "tools", "editor") + "/"
dev = [int(x,16) for x in json.load(open(E+"fonts/icons.json"))]
txt = "".join(open(E+f).read() for f in ("app.js","index.html","app.css"))
cat = open(os.path.join(ROOT, "src", "lay", "lay_catalog.cpp")).read()
found = set(re.findall(r'&#x(f[0-9a-f]{3});', txt)) | set(re.findall(r'"(f[0-9a-f]{3})"', txt)) | set(re.findall(r'\\\\?u?([fF][0-9a-fA-F]{3})"', txt)) | set(re.findall(r'"(f[0-9a-f]{3})"', cat))
found |= set(re.findall(r'content: "\\\\(f[0-9a-f]{3})"', txt))
cps = sorted(set(dev) | {int(x,16) for x in found if x.lower().startswith("f")})
f = TTFont(os.path.join(ROOT, "tools", "fonts", "FontAwesome5.woff"))
have = set(f.getBestCmap())
print("fehlend:", [hex(c) for c in cps if c not in have])
cps = [c for c in cps if c in have]
opt = subset.Options(); opt.hinting=False; opt.layout_features=[]; opt.flavor="woff"; opt.name_IDs=["*"]
s = subset.Subsetter(opt); s.populate(unicodes=cps); s.subset(f)
f.flavor="woff"; f.save(E+"ui-icons.woff")
print(len(cps), "Symbole")
