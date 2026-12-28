"""Build a patched copy of RetroZilla 2.3 en-US comm.jar from pinned inputs."""
import argparse
from hashlib import sha256
import json
from pathlib import Path
import tarfile
import zipfile

HERE = Path(__file__).resolve().parent
JAR = "4963facaa765fc66e879441b571f888b1185bda66c1af1d36f7b3ebb34e5ecbb"
HANDLER = "content/navigator/nsBrowserStatusHandler.js"
ANCHOR = b"  onLocationChange : function(aWebProgress, aRequest, aLocation)\n  {\n"
# npm pack --ignore-scripts produces these exact upstream archives.
PACKAGES = (
    ("json3-3.3.3", "lib/json3.min.js", "LICENSE",
     "dfe55d6d061edbbfae656cbb27faf7f2d240d0bf99fbd4b5e5c2b81befbd4336"),
    ("promise-polyfill-8.3.0", "dist/polyfill.min.js", "LICENSE",
     "7253694a4832939787e0aa6ef2b86e834aa4cbd204dcc110d5ff979a587cd667"),
    ("classlist.js-1.1.20150312", "classList.min.js", "LICENSE.md",
     "230811008afe8e21e04078dec160b581c8a511c9e972009b0484429d069409aa"),
    ("sizzle-2.3.10", "dist/sizzle.min.js", "LICENSE.txt",
     "7addb675acea62b759f20ae0cc8d196551d3475db7ca1b159d246b405ac7b447"),
    ("whatwg-fetch-2.0.4", "fetch.js", "LICENSE",
     "4258863744692afc3715cb0250f48a7b15d41424ccc6f8261e21ba1ebe3bb57f"),
)


def check(path, digest):
    if sha256(path.read_bytes()).hexdigest() != digest:
        raise ValueError(f"unexpected input: {path}")


def bundle(cache):
    scripts, notices = [], []
    for package, script, license_file, digest in PACKAGES:
        path = cache / (package + ".tgz")
        check(path, digest)
        with tarfile.open(path, "r:gz") as archive:
            source = archive.extractfile("package/" + script).read().decode("utf-8")
            notice = archive.extractfile("package/" + license_file).read().decode("utf-8")
        if script == "fetch.js":
            # Gecko 1.8 lacks getOwnPropertyNames. Only use enumerable own
            # properties for plain header objects. Leave XHR security intact.
            call = "Object.getOwnPropertyNames(headers)"
            if source.count(call) != 1:
                raise ValueError("unknown fetch implementation")
            source = source.replace(call, """(function (h) {
      var keys = [];
      for (var key in h)
        if (Object.prototype.hasOwnProperty.call(h, key)) keys.push(key);
      return keys;
    })(headers)""")
        scripts.append(source)
        notices.extend((package, notice))
        if script == "dist/sizzle.min.js":
            scripts.append((HERE / "content.js").read_text())
    return "\n;\n".join(scripts), "\n\n".join(notices)


def build(original, cache, output):
    check(original, JAR)
    payload, notices = bundle(cache)
    hook = (HERE / "location.js").read_text().replace("G9_CONTENT_SOURCE", json.dumps(payload))
    with zipfile.ZipFile(original) as src:
        handler = src.read(HANDLER)
        if handler.count(ANCHOR) != 1:
            raise ValueError("unknown location handler")
        updated = handler.replace(ANCHOR, ANCHOR + hook.encode("utf-8"))
        with zipfile.ZipFile(output, "x") as dst:
            for entry in src.infolist():
                data = updated if entry.filename == HANDLER else src.read(entry)
                dst.writestr(entry, data)
            dst.writestr(zipfile.ZipInfo("GLASS9X-LICENSES.txt"), notices)
    print(sha256(output.read_bytes()).hexdigest(), output)


if __name__ == "__main__":
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("original", type=Path)
    ap.add_argument("cache", type=Path)
    ap.add_argument("output", type=Path)
    args = ap.parse_args()
    build(args.original, args.cache, args.output)
