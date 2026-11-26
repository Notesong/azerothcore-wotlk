"""Compile actual staged formation methods against isolated fakes and TEMP storage."""
from pathlib import Path
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[1]
source = (ROOT / "src/PresenceBridge.cpp").read_text("utf-8")
header_path = ROOT / "core/TargetedMovementGenerator.h"
if not header_path.exists():
    source_root = next(parent for parent in ROOT.parents if (parent / "src/server/game").is_dir())
    header_path = source_root / "src/server/game/Movement/MovementGenerators/TargetedMovementGenerator.h"
header = header_path.read_text("utf-8")
methods = source[
    source.index("    FollowFormation SavedFollowFormation("):source.index("    void CaptureBagReportCommand(")
]
command = source[source.index("struct FollowFormationCommand"):source.index("struct BagReportCommand")]
helpers = source[source.index("std::string Text("):source.index("std::string Timestamp()")]
text = Path(__file__).with_suffix(".cpp.in").read_text("utf-8")
getter = next(line.strip() for line in header.splitlines() if "float GetFollowAngle()" in line)
text = text.replace("/*@@ANGLE_GETTER@@*/", getter)
native_begin = source.index('        if (type == "follow")')
native_end = source.index('        if (type == "attack")', native_begin)
text = text.replace("/*@@NATIVE_FOLLOW@@*/", source[native_begin:native_end])
text = text.replace("/*@@JSON_HELPERS@@*/", helpers + command).replace("/*@@METHODS@@*/", methods)
assert "@@" not in text and "@ @" not in text
assert "FollowFormationAngle(SavedFollowFormation(player->GetGUID()))" in source
assert "CaptureFollowFormationCommand(session, event);" in source
assert "ProcessFollowFormationCommands(*actor, player);" in source
assert "RefreshFollowFormation(*actor, player);" in source
assert 'self["follow_formation"] = FollowFormationSnapshot(player);' in source
assert "_followFormationCommands.erase(session);" in source
with tempfile.TemporaryDirectory(prefix="presence-follow-formation-") as temporary:
    folder = Path(temporary)
    cpp = folder / "formation.cpp"
    cpp.write_text(text, encoding="utf-8", newline="\n")
    command_file = folder / "run.cmd"
    setup = r"C:\Games\AzerothCore\tools\VSBuildTools\VC\Auxiliary\Build\vcvars64.bat"
    command_file.write_text(
        f'@echo off\ncall "{setup}" >nul\n'
        'if errorlevel 1 exit /b %errorlevel%\n'
        'cl /nologo /std:c++20 /EHsc /W4 /WX '
        f'/I"{ROOT / "src"}" '
        '/I"C:\\Games\\AzerothCore\\source\\modules\\mod-presence-bridge\\src" '
        '/I"C:\\Games\\AzerothCore\\tools\\boost_1_81_0" '
        f'"{cpp}" /Fe:"{cpp.with_suffix(".exe")}" /Fo:"{cpp.with_suffix(".obj")}"\n'
        'if errorlevel 1 exit /b %errorlevel%\n'
        f'"{cpp.with_suffix(".exe")}" "{folder}"\n',
        encoding="utf-8", newline="\r\n",
    )
    subprocess.run(["cmd.exe", "/d", "/c", str(command_file)], check=True, cwd=folder)
