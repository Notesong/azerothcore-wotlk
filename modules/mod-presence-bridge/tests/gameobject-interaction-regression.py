"""Compile actual normal GO readiness, dispatch and point-stop methods against isolated state."""
from pathlib import Path
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[1]
production = (ROOT / "src/PresenceBridge.cpp").read_text(encoding="utf-8")


def part(start, end):
    begin = production.index(start)
    return production[begin:production.index(end, begin)]


parts = {
    "@@HELPERS@@": part("std::string Text(", "std::string Timestamp("),
    "@@INTERACTION_FACTS@@": part("bool NormalGameObjectUseRange(", "bool ApproachSourceEligible("),
    "@@RESPONSE@@": part("    Json::object Response(", "    Json::object Request("),
    "@@INTERACT@@": part("    Json::object InteractGameObject(", "    Json::object CapturePartyInvite("),
    "@@STOP@@": part("    void StopOwnedPointForInteraction(", "    void CompleteOwnedPointMovement("),
}
text = Path(__file__).with_suffix(".cpp.in").read_text(encoding="utf-8")
for key, value in parts.items():
    assert text.count(key) == 1
    text = text.replace(key, value)

assert "return InteractGameObject(request, actor, player, gameObject);" in production
assert "NPC interaction requires normal interaction distance and line of sight" in production
assert "Loot requires normal interaction range and line of sight" in production

with tempfile.TemporaryDirectory(prefix="normal-go-interaction-") as folder:
    folder = Path(folder)
    cpp = folder / "normal-go-interaction.cpp"
    cpp.write_text(text, encoding="utf-8", newline="\n")
    setup = Path(r"C:\Games\AzerothCore\tools\VSBuildTools\VC\Auxiliary\Build\vcvars64.bat")
    boost = Path(r"C:\Games\AzerothCore\tools\boost_1_81_0")
    executable = cpp.with_suffix(".exe")
    compile_command = (
        "cl /nologo /std:c++20 /EHsc /W4 /WX "
        f'/I"{boost}" /I"{ROOT / "src"}" /I"{ROOT / "tests"}" "{cpp}" '
        f'/Fe:"{executable}" /Fo:"{cpp.with_suffix(".obj")}"'
    )
    cmd = folder / "run.cmd"
    cmd.write_text(
        "@echo off\n"
        f'call "{setup}" >nul\n'
        "if errorlevel 1 exit /b %errorlevel%\n"
        f"{compile_command}\n"
        "if errorlevel 1 exit /b %errorlevel%\n"
        f'"{executable}"\n',
        encoding="utf-8",
        newline="\r\n",
    )
    subprocess.run(["cmd.exe", "/d", "/c", str(cmd)], check=True, cwd=folder)
