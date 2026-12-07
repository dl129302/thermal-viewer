#!/usr/bin/env python3
"""Copies every non-system library the app uses into the .app, and points the app at its own copies.

Build-time helper only (the finished app does not use Python). Used instead of macdeployqt, which cannot
resolve this Homebrew Qt's @rpath references. Usage: bundle.py "build/Thermal Viewer.app"
"""
import html
import json
import os
import re
import shutil
import subprocess
import sys

APP = os.path.abspath(sys.argv[1])
EXE = os.path.join(APP, "Contents", "MacOS", "Thermal Viewer")
FW = os.path.join(APP, "Contents", "Frameworks")
PLUGINS = os.path.join(APP, "Contents", "PlugIns")
QT = os.path.realpath("/usr/local/opt/qtbase")
# Where @rpath references are looked for when the binary's own rpaths do not find them.
FALLBACK = ["/usr/local/opt/qtbase/lib", "/usr/local/opt/qtsvg/lib", "/usr/local/opt/opencv/lib", "/usr/local/lib"]
QT_PLUGINS = ["platforms/libqcocoa.dylib", "styles/libqmacstyle.dylib"]


def run(*args):
    return subprocess.run(args, check=True, capture_output=True, text=True).stdout


def is_system(path):
    return path.startswith(("/usr/lib/", "/System/"))


def deps(binary):
    out = run("otool", "-L", binary).splitlines()[1:]
    names = [l.strip().split(" (")[0] for l in out]
    own_id = run("otool", "-D", binary).splitlines()[1:]
    return [n for n in names if n not in own_id]


def rpaths(binary):
    out = run("otool", "-l", binary)
    return re.findall(r"cmd LC_RPATH\n\s+cmdsize \d+\n\s+path (.+?) \(offset", out)


def resolve(name, binary):
    """Real file a load command refers to, or None for system libraries."""
    if is_system(name):
        return None
    here = os.path.dirname(os.path.realpath(binary))
    if name.startswith("@loader_path/"):
        return os.path.realpath(os.path.join(here, name[len("@loader_path/"):]))
    if name.startswith("@executable_path/"):
        return os.path.realpath(os.path.join(os.path.dirname(EXE), name[len("@executable_path/"):]))
    if name.startswith("@rpath/"):
        rest = name[len("@rpath/"):]
        bases = [p.replace("@loader_path", here).replace("@executable_path", os.path.dirname(EXE)) for p in rpaths(binary)]
        for base in bases + FALLBACK:
            cand = os.path.join(base, rest)
            if os.path.exists(cand) and not cand.startswith(APP):
                return os.path.realpath(cand)
        raise SystemExit(f"cannot find {name} (needed by {binary})")
    return os.path.realpath(name)


def framework_of(path):
    m = re.search(r"(.*/([^/]+)\.framework)/", path)
    return (m.group(1), m.group(2)) if m else (None, None)


copied = {}  # real source path -> new install name


def bundle(real, ref_name):
    """Copies one library into Frameworks (once) and returns the install name the app should use."""
    if real in copied:
        return copied[real]
    fw_dir, fw_name = framework_of(real)
    if fw_dir:
        dest_fw = os.path.join(FW, fw_name + ".framework")
        if not os.path.exists(dest_fw):
            shutil.copytree(fw_dir, dest_fw, symlinks=True,
                            ignore=shutil.ignore_patterns("Headers", "*.prl", "*_debug*", "cmake", "*.pc"))
        inner = os.path.relpath(real, os.path.realpath(fw_dir))       # Versions/A/QtCore
        new = f"@executable_path/../Frameworks/{fw_name}.framework/{inner}"
        target = os.path.join(dest_fw, inner)
    else:
        base = os.path.basename(ref_name)
        target = os.path.join(FW, base)
        if not os.path.exists(target):
            shutil.copy2(real, target)
        new = f"@executable_path/../Frameworks/{base}"
    os.chmod(target, 0o755)
    copied[real] = new
    target_source[target] = real
    fix(target, new)
    return new


def fix(target, new_id=None):
    """Rewrites a binary's references to point into the app, bundling what it needs."""
    args = []
    if new_id:
        args += ["-id", new_id]
    for name in deps(target):
        real = resolve(name, target_source.get(target, target))
        if real is None:
            continue
        args += ["-change", name, bundle(real, name)]
    for rp in rpaths(target):
        if not rp.startswith("@"):
            args += ["-delete_rpath", rp]
    if args:
        subprocess.run(["install_name_tool", *args, target], check=True, capture_output=True)


target_source = {}  # bundled path -> original path, so @loader_path/@rpath resolve against the original

LICENSE_NAMES = re.compile(r"^(licen[cs]e|copying|notice)", re.I)
SOURCE = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
# Packages whose licences are added by hand: Homebrew's Qt has no licence file, and GCC's runtime
# libraries (pulled in by OpenBLAS) are covered by the GCC Runtime Library Exception.
EXTRA_TEXTS = {"qtbase": ["LGPL-3.0.txt", "GPL-3.0.txt"], "qtsvg": ["LGPL-3.0.txt", "GPL-3.0.txt"]}


def write_text_page(path, title, text):
    """Plain text as an HTML page (the help viewer would misread licence texts containing <...> as HTML)."""
    with open(path, "w") as out:
        out.write(f'<!DOCTYPE html><html><head><meta charset="utf-8"><title>{html.escape(title)}</title></head><body>'
                  f'<p><a href="../help/licenses.html">Back to licences</a></p><pre>{html.escape(text)}</pre></body></html>')


def write_licences():
    """Copies the licence of every bundled Homebrew package into Resources/licenses and lists them in
    Resources/help/licenses.html (Help > Third-Party Licences)."""
    pkgs = {}
    for real in copied:
        m = re.match(r"/usr/local/Cellar/([^/]+)/([^/]+)/", real)
        if m:
            pkgs[m.group(1)] = os.path.join("/usr/local/Cellar", m.group(1), m.group(2))
    info = {}
    try:
        out = run("brew", "info", "--json=v2", *sorted(pkgs))
        for f in json.loads(out)["formulae"]:
            info[f["name"]] = (f.get("license") or "see licence text", f.get("homepage") or "")
    except Exception as e:   # brew missing or offline: still copy the texts
        print("note: could not ask Homebrew for licence names:", e)
    res = os.path.join(APP, "Contents", "Resources")
    lic_dir = os.path.join(res, "licenses")
    shutil.rmtree(lic_dir, ignore_errors=True)
    os.makedirs(lic_dir)
    rows = []
    for name, cellar in sorted(pkgs.items()):
        texts = []
        for f in sorted(os.listdir(cellar)):
            if LICENSE_NAMES.match(f) and os.path.isfile(os.path.join(cellar, f)):
                texts.append((f, open(os.path.join(cellar, f), errors="replace").read()))
        for f in EXTRA_TEXTS.get(name, []):
            texts.append((f, open(os.path.join(SOURCE, "packaging", "licenses", f)).read()))
        spdx, home = info.get(name, ("see licence text", ""))
        body = [f"{name} ({os.path.basename(cellar)})", f"Licence: {spdx}", f"Home page: {home}", ""]
        if name in ("qtbase", "qtsvg"):
            body += ["Qt is used under the GNU LGPL version 3. It is linked dynamically: the Qt frameworks in",
                     "Thermal Viewer.app/Contents/Frameworks can be replaced with your own build of the same",
                     "version. Qt source code: https://download.qt.io/official_releases/qt/", ""]
        for f, t in texts:
            body += [f"==================== {f} ====================", t]
        if not texts:
            body.append("Homebrew does not ship a separate licence file for this package; see its home page.")
        write_text_page(os.path.join(lic_dir, name + ".html"), name, "\n".join(body))
        rows.append(f'<tr><td><a href="../licenses/{name}.html">{html.escape(name)}</a></td>'
                    f'<td>{html.escape(os.path.basename(cellar))}</td><td>{html.escape(spdx)}</td></tr>')
    write_text_page(os.path.join(lic_dir, "real-esrgan-model.html"), "Real-ESRGAN model",
                    open(os.path.join(SOURCE, "models", "README.txt")).read())
    rows.insert(0, '<tr><td><a href="../licenses/real-esrgan-model.html">Real-ESRGAN general x4 v3</a></td>'
                   '<td>model</td><td>BSD-3-Clause</td></tr>')
    page = f"""<!DOCTYPE html><html><head><meta charset="utf-8"><title>Licences and credits</title>
<style>body {{ font-family: -apple-system, "Helvetica Neue", sans-serif; font-size: 14px; }} h1 {{ font-size: 22px; }}
td {{ padding: 2px 14px 2px 0; vertical-align: top; }} .note {{ color: #555555; }}</style></head><body>
<p><a href="index.html">Contents</a></p>
<h1>Licences and credits</h1>
<p>Thermal Viewer includes these open-source components. Click a name for its full licence text.</p>
<table><tr><th align="left">Component</th><th align="left">Version</th><th align="left">Licence</th></tr>
{chr(10).join(rows)}
</table>
<p>Qt is used under the GNU LGPL version 3 and is linked dynamically. Qt source code is available from
<a href="https://download.qt.io/official_releases/qt/">download.qt.io</a>.</p>
<p class="note">Thermal Viewer is not made by, affiliated with, or endorsed by Topdon or HIKMICRO.
Topdon, TC001 and HIKMICRO are trademarks of their owners and are used only to say which camera this app works with.</p>
</body></html>
"""
    with open(os.path.join(res, "help", "licenses.html"), "w") as f:
        f.write(page)
    print(f"wrote licences for {len(pkgs)} packages")


if __name__ == "__main__":
    os.makedirs(FW, exist_ok=True)
    fix(EXE)
    for rel in QT_PLUGINS:
        src = os.path.join(QT, "share/qt/plugins", rel)
        dst = os.path.join(PLUGINS, rel)
        os.makedirs(os.path.dirname(dst), exist_ok=True)
        shutil.copy2(src, dst)
        os.chmod(dst, 0o755)
        target_source[dst] = src
        fix(dst, f"@executable_path/../PlugIns/{rel}")
    with open(os.path.join(APP, "Contents", "Resources", "qt.conf"), "w") as f:
        f.write("[Paths]\nPlugins = PlugIns\n")
    print(f"bundled {len(copied)} libraries and {len(QT_PLUGINS)} Qt plug-ins")
    write_licences()
