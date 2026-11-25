"""Compile actual shared Follow transport branch with isolated carrier collision fixtures."""
from pathlib import Path
import subprocess
import tempfile
import sys
candidates=[parent for parent in Path(__file__).resolve().parents
    if (parent/'src/server/game/Movement/MovementGenerators/TargetedMovementGenerator.cpp').is_file()]
ROOT=next((parent for parent in candidates if (parent/'CMakeLists.txt').is_file()),candidates[0])
source=Path(sys.argv[1]) if len(sys.argv)>1 else ROOT/'src/server/game/Movement/MovementGenerators/TargetedMovementGenerator.cpp'
production=source.read_text(encoding='utf-8')
start=production.index('// Transport paths are local to the carrier.')
end=production.index('template<class T>\nbool FollowMovementGenerator<T>::DoUpdate',start)
preamble_start=end
preamble_end=production.index('    Creature* cOwner = owner->ToCreature();',preamble_start)
text=Path(__file__).with_suffix('.cpp.in').read_text(encoding='utf-8').replace('@@PRODUCTION@@',
    production[start:end]+production[preamble_start:preamble_end]+'    return false;\n}\n')
with tempfile.TemporaryDirectory(prefix='transport-follow-') as folder:
    folder=Path(folder)
    cpp=folder/'transport-follow.cpp'
    cpp.write_text(text,encoding='utf-8',newline='\n')
    cmd=folder/'run.cmd'
    setup=r'C:\Games\AzerothCore\tools\VSBuildTools\VC\Auxiliary\Build\vcvars64.bat'
    cmd.write_text(f'@echo off\ncall "{setup}" >nul\nif errorlevel 1 exit /b %errorlevel%\n'
        f'cl /nologo /std:c++20 /EHsc /W4 /WX /I"{Path(__file__).resolve().parent}" "{cpp}" '
        f'/Fe:"{cpp.with_suffix(".exe")}" /Fo:"{cpp.with_suffix(".obj")}"\n'
        'if errorlevel 1 exit /b %errorlevel%\n'
        f'"{cpp.with_suffix(".exe")}"\n',encoding='utf-8',newline='\r\n')
    subprocess.run(['cmd.exe','/d','/c',str(cmd)],check=True,cwd=folder)
