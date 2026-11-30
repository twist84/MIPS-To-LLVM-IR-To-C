"""Activate the installed Visual Studio x64 tools without a Node action."""
import os
from pathlib import Path
import shutil
import subprocess


def main():
    if os.name != "nt" or os.environ.get("RUNNER_ARCH") != "X64":
        raise RuntimeError("MSVC setup requires Windows x64")
    vswhere = Path(os.environ["ProgramFiles(x86)"]) / "Microsoft Visual Studio/Installer/vswhere.exe"
    installation = subprocess.check_output(
        [str(vswhere), "-latest", "-products", "*", "-requires",
         "Microsoft.VisualStudio.Component.VC.Tools.x86.x64",
         "-property", "installationPath", "-utf8"], encoding="utf-8-sig").strip()
    if not installation:
        raise RuntimeError("Visual Studio with x64 MSVC tools not found")
    batch = Path(installation) / "VC/Auxiliary/Build/vcvars64.bat"
    if not batch.is_file():
        raise RuntimeError(f"Missing developer environment script: {batch}")
    # cmd's CALL handles a quoted batch path. /u makes the built-in SET
    # output UTF-16LE, independent of the runner's console code page.
    command = f'"{os.environ["COMSPEC"]}" /d /u /c call "{batch}" >nul && set'
    output = subprocess.check_output(command, encoding="utf-16-le")
    current = {key.upper(): value for key, value in os.environ.items()}
    activated = {}
    for line in output.splitlines():
        if "=" not in line or line.startswith("="):
            continue
        key, value = line.split("=", 1)
        activated[key.upper()] = (key, value)
    path = activated["PATH"][1]
    for tool in ("cl.exe", "link.exe", "dumpbin.exe"):
        executable = shutil.which(tool, path=path)
        if not executable:
            raise RuntimeError(f"{tool} not available after vcvars64")
        print(f"{tool}: {executable}", flush=True)
    if (activated.get("VSCMD_ARG_TGT_ARCH", ("", ""))[1].lower() != "x64"
            or activated.get("VSCMD_ARG_HOST_ARCH", ("", ""))[1].lower() != "x64"
            or not all(activated.get(key, ("", ""))[1] for key in ("INCLUDE", "LIB"))):
        raise RuntimeError("Invalid x64 MSVC developer environment")

    # Export changes only. Never print the environment: it can contain
    # credentials. GitHub-managed variables must remain untouched.
    with open(os.environ["GITHUB_ENV"], "a", encoding="utf-8") as stream:
        for upper, (key, value) in activated.items():
            if (upper == "PATH" or upper.startswith(("GITHUB_", "RUNNER_", "ACTIONS_"))
                    or upper == "NODE_OPTIONS" or current.get(upper) == value):
                continue
            stream.write(f"{key}={value}\n")
    # GITHUB_PATH prepends the last entry first. Reverse the new entries
    # so the x64 MSVC tools retain the ordering from vcvars64.
    existing = {os.path.normcase(part) for part in current["PATH"].split(os.pathsep)}
    additions = [part for part in path.split(os.pathsep)
                 if part and os.path.normcase(part) not in existing]
    with open(os.environ["GITHUB_PATH"], "a", encoding="utf-8") as stream:
        for part in reversed(additions):
            stream.write(part + "\n")
    print(f"Activated Visual Studio x64 environment: {installation}", flush=True)


if __name__ == "__main__":
    main()
