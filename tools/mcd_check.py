"""reads back what mcdtest.exe wrote: every added label decodes to its text, every stock message
keeps its index and text.  python mcd_check.py <messoption.mcd>..."""
import sys
from mcd import Mcd

LABELS = ["3440x1440 (21:9)", "2560x1080 (21:9)", "1920x1080 (16:9)", "800x600 (4:3)", "5120x1440 (32:9)",
          "1280x1024 (5:4)"]
bad = 0
for path in sys.argv[1:]:
    old, new = Mcd(open(path, "rb").read()), Mcd(open(path + ".out", "rb").read())
    for i, text in enumerate(LABELS):
        k = new.find("MGRRFIX_RES_%02d" % i)
        got = new.line_text(new.message(k)["pars"][0]["lines"][0]["off"]) if k is not None else None
        bad += got != text
    for h, i in old.events:
        j = [x for e, x in new.events if e == h]
        same = j == [i] and all(
            new.line_text(a["off"]) == old.line_text(b["off"])
            for pa, pb in zip(new.message(i)["pars"], old.message(i)["pars"])
            for a, b in zip(pa["lines"], pb["lines"]))
        bad += not same
    hashes = [e for e, _ in new.events]
    bad += hashes != sorted(hashes)
    print(path, "ok" if not bad else "FAIL")
sys.exit(1 if bad else 0)
