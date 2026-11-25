"""Exercise actual AbstractFollower registration and Unit removal without a live server."""
from pathlib import Path
import subprocess
import tempfile

candidates = [
    parent for parent in Path(__file__).resolve().parents
    if (parent / "src/server/game/Movement/AbstractFollower.cpp").is_file()
]
root = next((parent for parent in candidates if (parent / "CMakeLists.txt").is_file()), candidates[0])
movement = root / "src/server/game/Movement"
header = (movement / "AbstractFollower.h").read_text(encoding="utf-8")
header = header[header.index("class Unit;"):header.rindex("#endif")]
follower = (movement / "AbstractFollower.cpp").read_text(encoding="utf-8")
follower = follower[follower.index("void AbstractFollower::SetTarget"):]
unit = (root / "src/server/game/Entities/Unit/Unit.cpp").read_text(encoding="utf-8")
start = unit.index("void Unit::RemoveAllFollowers()")
end = unit.index("void Unit::RemoveAllAuras()", start)
fixture = Path(__file__).with_suffix(".cpp.in").read_text(encoding="utf-8")
fixture = fixture.replace("@@ABSTRACT_FOLLOWER@@", header)
fixture = fixture.replace("@@TARGET_LIFETIME@@", follower + unit[start:end])
with tempfile.TemporaryDirectory(prefix="transport-target-lifetime-") as directory:
    directory = Path(directory)
    cpp = directory / "target-lifetime.cpp"
    cpp.write_text(fixture, encoding="utf-8", newline="\n")
    command = directory / "run.cmd"
    setup = r"C:\Games\AzerothCore\tools\VSBuildTools\VC\Auxiliary\Build\vcvars64.bat"
    command.write_text(
        f'@echo off\ncall "{setup}" >nul\nif errorlevel 1 exit /b %errorlevel%\n'
        f'cl /nologo /std:c++20 /EHsc /W4 /WX "{cpp}" '
        f'/Fe:"{cpp.with_suffix(".exe")}" /Fo:"{cpp.with_suffix(".obj")}"\n'
        'if errorlevel 1 exit /b %errorlevel%\n'
        f'"{cpp.with_suffix(".exe")}"\n',
        encoding="utf-8", newline="\r\n",
    )
    subprocess.run(["cmd.exe", "/d", "/c", str(command)], check=True, cwd=directory)
