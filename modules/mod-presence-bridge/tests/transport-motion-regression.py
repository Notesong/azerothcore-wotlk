"""Compile extracted staged contact, reconciliation and existing crossing methods offline."""

import argparse
from pathlib import Path
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[1]
parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument("--core-source-root", type=Path)
arguments = parser.parse_args()
source_root = arguments.core_source_root
if source_root is None:
    source_root = next(
        (parent for parent in ROOT.parents if (parent / "src/server/game").is_dir()), None
    )
if source_root is None:
    parser.error("--core-source-root is required outside the installed source tree")
production = (ROOT / "src/PresenceBridge.cpp").read_text(encoding="utf-8")
shared = (
    source_root / "src/server/game/Movement/MovementGenerators/TargetedMovementGenerator.cpp"
).read_text(encoding="utf-8")
contact = production[production.index("bool OwnedTransportContact("):production.index("struct Actor\n")]
reconcile_start = production.index("    bool ReconcileOwnedTransport(")
reconcile = production[reconcile_start:production.index("    void Update()", reconcile_start)]
transition = shared[
    shared.index("static bool TransportFollowDeckPoint("):shared.index("struct TransportFollowSupport")
]
world_point_start = shared.index(
    "static bool TransportFollowWorldPoint(Transport const* transport, Unit const* owner, G3D::Vector3& point)\n{"
)
transition += shared[world_point_start:shared.index("// Shore proof is static")]
text = Path(__file__).with_suffix(".cpp.in").read_text(encoding="utf-8")
for marker, snippet in (
    ("@@CONTACT@@", contact),
    ("@@TRANSITION@@", transition),
    ("@@RECONCILE@@", reconcile),
):
    text = text.replace(marker, snippet)
    assert marker not in text
reconcile_call = "if (!ReconcileOwnedTransport(name, *actor, player) || !registered())"
assert reconcile_call in production
for teleport_check in ("if (player->IsBeingTeleportedFar())", "if (player->IsBeingTeleportedNear())"):
    assert production.index(teleport_check) < production.index(reconcile_call)
with tempfile.TemporaryDirectory(prefix="presence-transport-motion-") as folder_name:
    folder = Path(folder_name)
    cpp = folder / "transport-motion.cpp"
    cpp.write_text(text, encoding="utf-8", newline="\n")
    command_file = folder / "run.cmd"
    setup = r"C:\Games\AzerothCore\tools\VSBuildTools\VC\Auxiliary\Build\vcvars64.bat"
    command_file.write_text(
        f'@echo off\ncall "{setup}" >nul\n'
        'if errorlevel 1 exit /b %errorlevel%\n'
        'cl /nologo /std:c++20 /EHsc /W4 /WX '
        '/I"C:\\Games\\AzerothCore\\tools\\boost_1_81_0" '
        f'"{cpp}" /Fe:"{cpp.with_suffix(".exe")}" /Fo:"{cpp.with_suffix(".obj")}"\n'
        'if errorlevel 1 exit /b %errorlevel%\n'
        f'"{cpp.with_suffix(".exe")}"\n',
        encoding="utf-8",
        newline="\r\n",
    )
    subprocess.run(["cmd.exe", "/d", "/c", str(command_file)], check=True, cwd=folder)
