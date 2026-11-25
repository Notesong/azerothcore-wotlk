"""Compile actual headless portal dispatch and core geometry against isolated native-shaped fixtures."""
import argparse
from pathlib import Path
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[1]
parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument("--core-source-root", type=Path)
args = parser.parse_args()
core = args.core_source_root
if core is None:
    core = next((path for path in ROOT.parents
                 if (path / "src/server/game/Entities/Player/Player.cpp").is_file()), None)
if core is None:
    parser.error("--core-source-root is required outside an AzerothCore module checkout")
production = (ROOT / "src/PresenceBridge.cpp").read_text(encoding="utf-8")
player = (core / "src/server/game/Entities/Player/Player.cpp").read_text(encoding="utf-8")
position = (core / "src/server/game/Entities/Object/Position.cpp").read_text(encoding="utf-8")

def section(text, start, end):
    begin = text.index(start)
    return text[begin:text.index(end, begin)]

parts = {
    "@@PRODUCTION_GHOST@@": section(production, "bool IsReleasedGhost(", "enum class RecoverySpell"),
    "@@PRODUCTION_BOX@@": position[position.index("bool Position::IsWithinBox("):],
    "@@PRODUCTION_GEOMETRY@@": section(player, "bool Player::IsInAreaTriggerRadius(", "bool Player::CanBeGameMaster("),
    "@@PRODUCTION_METHODS@@": section(production, "    bool QuestAreaTriggerPlayerReady(",
                                      "    bool ReconcileOwnedTransport("),
}
# Extract the exact balanced function rather than unrelated adjacent Position methods.
box = parts["@@PRODUCTION_BOX@@"]
brace = box.index("{")
depth = 0
for index in range(brace, len(box)):
    depth += (box[index] == "{") - (box[index] == "}")
    if depth == 0:
        parts["@@PRODUCTION_BOX@@"] = box[:index + 1]
        break
text = (ROOT / "tests/area-trigger-fakes.h").read_text(encoding="utf-8")
for marker, body in parts.items():
    assert text.count(marker) == 1
    text = text.replace(marker, body)
assert "if (!ProcessPortalAreaTriggers(*actor, player))" in production
fixture = (ROOT / "tests/area-trigger-regression.cpp.in").read_text(encoding="utf-8")
with tempfile.TemporaryDirectory(prefix="presence-area-trigger-") as folder:
    folder = Path(folder)
    (folder / "area-trigger-fakes.h").write_text(text, encoding="utf-8", newline="\n")
    cpp = folder / "area-trigger-regression.cpp"
    cpp.write_text(fixture, encoding="utf-8", newline="\n")
    setup = r"C:\Games\AzerothCore\tools\VSBuildTools\VC\Auxiliary\Build\vcvars64.bat"
    command = (
        f'@echo off\ncall "{setup}" >nul\n'
        'if errorlevel 1 exit /b %errorlevel%\n'
        f'cl /nologo /std:c++20 /EHsc /W4 /WX /I"{ROOT / "src"}" /I"{folder}" '
        f'"{cpp}" /Fe:"{cpp.with_suffix(".exe")}" /Fo:"{cpp.with_suffix(".obj")}"\n'
        'if errorlevel 1 exit /b %errorlevel%\n'
        f'"{cpp.with_suffix(".exe")}"\n'
    )
    cmd = folder / "run.cmd"
    cmd.write_text(command, encoding="utf-8", newline="\r\n")
    subprocess.run(["cmd.exe", "/d", "/c", str(cmd)], cwd=folder, check=True)
