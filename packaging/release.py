"""Build the five Riox desktop distributions from an Apple Silicon Mac."""
import argparse
import base64
import fcntl
import getpass
import hashlib
import io
import json
import os
import plistlib
from pathlib import Path
import re
import shlex
import shutil
import subprocess
import tarfile
import tempfile
import time
import uuid
import zipfile

ROOT = Path(__file__).resolve().parents[1]
CACHE = Path.home() / "Library/Caches/cirnobox/riox"
BUILD = ROOT / "build"
DESKTOP = ("macos-arm64", "windows-x64", "windows-arm64")
LINUX = ("linux-arm64", "linux-x64")
VM = os.getenv("RIOX_VM", "Ubuntu Linux")
USER = os.getenv("RIOX_VM_USER", getpass.getuser())
EXCLUDE = (".md", ".mdx", ".markdown", ".mdown", ".mkd", ".ds_store")


def digest(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def guest(command, data=b""):
    cmd = ["prlctl", "exec", VM, "runuser -u " + shlex.quote(USER) +
           " -- bash -c " + shlex.quote("set -eu; umask 077; " + command)]
    for attempt in range(3):
        result = subprocess.run(cmd, input=data, capture_output=True)
        if not result.returncode:
            return result.stdout
        message = (result.stdout + result.stderr).decode(errors="replace")
        if attempt == 2 or not re.search("PrlJob_Get(Result|RetCode).*Invalid argument", message):
            raise RuntimeError(f"Parallels {VM} ({USER})\n{message[-3000:]}")
        time.sleep(2)


def ensure_vm():
    status = subprocess.check_output(["prlctl", "status", VM], text=True).strip()
    if status.endswith((" stopped", " suspended", " paused")):
        print("正在启动", VM)
        subprocess.run(["prlctl", "resume" if status.endswith(" paused") else "start", VM], check=True)
        for _ in range(30):
            try:
                guest("true")
                break
            except RuntimeError:
                time.sleep(2)
    guest('test "$(uname -m)" = aarch64')


def source_filter(member):
    if member.isdir() or (member.isfile() and not member.name.lower().endswith(EXCLUDE)):
        return member
    return None


def linux(work, out):
    print("正在构建 Linux ARM64 和 x64，使用 Parallels", VM)
    for arch in ("arm64", "amd64"):
        subprocess.run(["go", "build", "-o", work / ("linux-" + arch), "./cmd/srvxd"],
                       cwd=ROOT.parent / "srvx", check=True,
                       env=dict(os.environ, GOOS="linux", GOARCH=arch, CGO_ENABLED="0"))
    src = work / "sources.tar.gz"
    with tarfile.open(src, "w:gz") as archive:
        for project, parts in (("riox", "apps assets gnome kde media src packaging CMakeLists.txt"),
                               ("srvx", "client include CMakeLists.txt")):
            for part in parts.split():
                archive.add(ROOT.parent / project / part, project + "/" + part,
                            filter=source_filter)
        for arch in ("linux-arm64", "linux-amd64"):
            archive.add(work / arch, arch)
    remote = ".cache/riox-release/work-" + uuid.uuid4().hex
    enter = f'cd "$HOME/{remote}"; '
    try:
        guest(f'mkdir -p "$HOME/{remote}"; ' + enter + "tar xzf -", src.read_bytes())
        log = guest(enter + "bash riox/packaging/linux.sh")
        (CACHE / "linux.log").write_bytes(log)
        for target in LINUX:
            name = target + ".tar.gz"
            path = out / name
            path.write_bytes(base64.b64decode(guest(enter + "base64 " + name)))
            if (digest(path) + "  " + name).encode() not in log:
                raise RuntimeError(name + " 虚拟机传输校验失败")
    finally:
        guest(f'rm -rf "$HOME/{remote}"')


def sources():
    # Use the project's pinned URLs and hashes for all three desktop builds.
    cache = CACHE / "sources"
    cache.mkdir(exist_ok=True)
    for cmake in ("deps", "audio"):
        config = (ROOT / "media" / (cmake + ".cmake")).read_text()
        for name, url, sha in re.findall(r"FetchContent_Declare\((\w+)\s+URL\s+(\S+)\s+URL_HASH SHA256=([a-f0-9]{64})", config):
            dest = cache / name
            marker = dest / ".source-sha256"
            if marker.exists() and marker.read_text() == sha:
                continue
            with tempfile.TemporaryDirectory(dir=cache) as tmp:
                archive = Path(tmp) / "source.tar.gz"
                subprocess.run(["curl", "-fsSL", "--retry", "3", url, "-o", archive], check=True)
                if digest(archive) != sha:
                    raise RuntimeError(name + " 源码校验失败")
                tree = Path(tmp) / name
                tree.mkdir()
                subprocess.run(["tar", "xf", archive, "--strip-components", "1", "-C", tree], check=True)
                if dest.exists():
                    shutil.rmtree(dest)
                tree.rename(dest)
                marker.write_text(sha)


def desktop(target, work, out):
    print("正在构建", target)
    stage = work / target
    log = CACHE / (target + ".log")
    with log.open("wb") as handle:
        result = subprocess.run(["bash", "packaging/desktop.sh", target, CACHE, stage],
                                stdout=handle, stderr=subprocess.STDOUT)
    if result.returncode:
        raise RuntimeError(str(log) + "\n" + log.read_text(errors="replace")[-2400:])
    with zipfile.ZipFile(out / (target + ".zip"), "w", zipfile.ZIP_DEFLATED) as archive:
        roots = ["Riox.app"] if target.startswith("macos") else ["bin", "share/riox"]
        for folder in roots:
            for path in sorted((stage / folder).rglob("*")):
                if path.is_file() and not path.name.lower().endswith(EXCLUDE):
                    name = path.relative_to(stage).as_posix()
                    archive.write(path, "Riox.exe" if name == "bin/Riox.exe" else name)


def verify(target, path):
    windows = target.startswith("windows")
    arm = target.endswith("arm64")
    mac = target.startswith("macos")
    if mac:
        programs = ["Riox.app/Contents/" + p for p in ("MacOS/Riox", "Helpers/rioxd", "Helpers/srvxd", "Helpers/RioxDock")]

    else:
        programs = ["bin/" + p + (".exe" if windows else "") for p in ("Riox", "rioxd", "srvxd")]
    if windows:
        programs[0] = "Riox.exe"
    required = ["Riox.app/Contents/Resources/LICENSE" if mac else "bin/badges/LICENSE"]
    if target in LINUX:
        programs.extend(["bin/riox-clipboard", "bin/riox-icons"])
        runtime = []
        for line in (ROOT / "packaging/virtual-runtime.txt").read_text().splitlines():
            soname, package = line.split()
            runtime.append("lib/" + soname)
            required.append("share/riox/licenses/" + package + "/copyright")
        required.append("share/applications/org.cirnobox.Riox.desktop")
        script = "share/riox/kwin/riox-window-identity.kwinscript"
        gnome = "share/riox/gnome/riox@cirnobox.org.shell-extension.zip"
        required.extend([script, gnome, "share/riox/kwin/org.cirnobox.Riox.KWin.desktop.in"])
        with tarfile.open(path, "r:gz") as archive:
            names = archive.getnames()
            with zipfile.ZipFile(io.BytesIO(archive.extractfile(gnome).read())) as plugin:
                if sorted(plugin.namelist()) != ["extension.js", "metadata.json", "windows.js"] or plugin.testzip():
                    raise RuntimeError("GNOME 扩展归档不完整")
                if json.loads(plugin.read("metadata.json")).get("uuid") != "riox@cirnobox.org":
                    raise RuntimeError("GNOME 扩展标识不匹配")
            with zipfile.ZipFile(io.BytesIO(archive.extractfile(script).read())) as plugin:
                if sorted(plugin.namelist()) != ["contents/code/main.js", "metadata.json"] or plugin.testzip():
                    raise RuntimeError("KWin 脚本归档不完整")
                meta = json.loads(plugin.read("metadata.json"))
                if (meta.get("KPackageStructure") != "KWin/Script" or
                        meta["KPlugin"]["Id"] != "riox-window-identity" or
                        meta["KPlugin"].get("EnabledByDefault") is not False):
                    raise RuntimeError("KWin 插件标识或启用策略不匹配")
            for name in programs + runtime + ["bin/riox-portal.so", "bin/riox-virtual.so"]:
                if name in programs and not archive.getmember(name).mode & 0o111:
                    raise RuntimeError(name + " 缺少执行权限")
                header = archive.extractfile(name).read(20)
                if header[:5] != b"\x7fELF\x02" or header[18:20] != (b"\xb7\0" if arm else b">\0"):
                    raise RuntimeError(target + " 架构错误 " + name)
    else:
        licenses = "Riox.app/Contents/Resources/Licenses/" if mac else "share/riox/"
        required.extend(licenses + p for p in ("audio/COPYING", "audio/COPYING.Xiph", "openh264/LICENSE", "zstd/LICENSE"))
        with zipfile.ZipFile(path) as archive:
            names = archive.namelist()
            if mac:
                info = plistlib.loads(archive.read("Riox.app/Contents/Info.plist"))
                for field in ("CFBundleName", "CFBundleDisplayName"):
                    if info.get(field) != "Riox":
                        raise RuntimeError("macOS 应用名称错误 " + field)
            if archive.testzip():
                raise RuntimeError(path.name + " CRC 校验失败")
            for name in programs:
                with archive.open(name) as handle:
                    header = handle.read(4096)
                if mac:
                    valid = header[:8] == bytes.fromhex("cffaedfe0c000001") and (archive.getinfo(name).external_attr >> 16) & 0o111
                else:
                    pos = int.from_bytes(header[60:64], "little")
                    valid = header[:2] == b"MZ" and header[pos:pos+6] == b"PE\0\0" + (b"\x64\xaa" if arm else b"\x64\x86")
                if not valid:
                    raise RuntimeError(target + " 可执行文件错误 " + name)
    missing = set(required).difference(names)
    unwanted = [name for name in names if name.lower().endswith(EXCLUDE)]
    unwanted.extend(n for n in names if (mac and not n.startswith("Riox.app/"))
                    or n == "bin/Riox.exe" or Path(n).stem == "RioxNetwork")
    if missing or unwanted:
        raise RuntimeError(f"{target} 缺失 {missing}，多余 {unwanted}")
    if mac:
        # Verify the extracted distribution too. Excluding a sealed resource
        # after signing would otherwise invalidate the delivered bundle.
        with tempfile.TemporaryDirectory(dir=path.parent) as tmp:
            subprocess.run(["ditto", "-x", "-k", path, tmp], check=True)
            app = Path(tmp) / "Riox.app"
            subprocess.run(["codesign", "--verify", "--strict", "--deep", app], check=True)
            if os.environ.get("RIOX_MAC_TEAM") != "adhoc":
                for program in [app] + [Path(tmp) / p for p in programs[1:]]:
                    identifier = "org.cirnobox.riox"
                    if program != app:
                        identifier += "." + program.name
                    req = f'identifier "{identifier}" and anchor apple generic and certificate leaf[field.1.2.840.113635.100.6.1.13] exists'
                    if program == app:
                        details = subprocess.check_output(["codesign", "-dv", app], stderr=subprocess.STDOUT, text=True)
                        team = re.search(r"^TeamIdentifier=([A-Z0-9]{10})$", details, re.M)
                        if not team:
                            raise RuntimeError("macOS 签名缺少开发团队")
                    req += f' and certificate leaf[subject.OU] = "{team.group(1)}"'
                    subprocess.run(["codesign", "--verify", "--strict", "-R", "=" + req, program], check=True)
    print("校验通过", path.name)
    return digest(path) + "  " + path.name + "\n"


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--clean", action="store_true", help="先清理本机编译中间文件，保留依赖和工具链")
    args = parser.parse_args()
    os.chdir(ROOT)
    os.environ.setdefault("RIOX_JOBS", str(min(os.cpu_count() or 4, 8)))
    CACHE.mkdir(parents=True, exist_ok=True)
    BUILD.mkdir(exist_ok=True)
    lock = (CACHE / "build.lock").open("a")
    try:
        fcntl.flock(lock, fcntl.LOCK_EX | fcntl.LOCK_NB)
    except BlockingIOError:
        raise SystemExit("已有打包任务正在运行")
    for cmd in ("prlctl", "go", "cmake", "ninja", "x86_64-w64-mingw32-g++", "codesign"):
        if not shutil.which(cmd):
            raise RuntimeError("找不到 " + cmd)
    ensure_vm()
    sources()
    with tempfile.TemporaryDirectory(prefix=".pack-", dir=BUILD) as tmp:
        work = Path(tmp)
        out = work / "out"
        out.mkdir()
        for target in DESKTOP:
            if args.clean and (CACHE / target).exists():
                shutil.rmtree(CACHE / target)
            desktop(target, work, out)
        linux(work, out)
        sums = ""
        for target in DESKTOP + LINUX:
            sums += verify(target, out / (target + (".zip" if target in DESKTOP else ".tar.gz")))
        release = BUILD / "release"
        release.mkdir(exist_ok=True)
        for path in out.iterdir():
            path.replace(release / path.name)
        (out / "SHA256SUMS").write_text(sums)
        (out / "SHA256SUMS").replace(release / "SHA256SUMS")
        print("已生成五个发布包", release)


if __name__ == "__main__":
    try:
        main()
    except (RuntimeError, OSError, subprocess.CalledProcessError) as error:
        raise SystemExit(f"打包失败，{error}")
