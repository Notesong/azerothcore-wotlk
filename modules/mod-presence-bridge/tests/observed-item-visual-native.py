"""Compile the actual native aura-to-visual adapter without a game connection."""
from pathlib import Path
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[1]
production = (ROOT / 'src/PresenceBridge.cpp').read_text(encoding='utf-8')
begin = production.index('    void PlayObservedItemVisual(')
method = production[begin:production.index('    void ProcessItemUse(', begin)]
template = Path(__file__).with_suffix('.cpp.in').read_text(encoding='utf-8')
assert template.count('@@PRODUCTION_VISUAL@@') == 1
with tempfile.TemporaryDirectory(prefix='presence-item-visual-') as folder:
    folder = Path(folder)
    cpp = folder / 'item-visual.cpp'
    cpp.write_text(template.replace('@@PRODUCTION_VISUAL@@', method), encoding='utf-8', newline='\n')
    cmd = folder / 'run.cmd'
    setup = r'C:\Games\AzerothCore\tools\VSBuildTools\VC\Auxiliary\Build\vcvars64.bat'
    cmd.write_text(f'@echo off\ncall "{setup}" >nul\n'
        'if errorlevel 1 exit /b %errorlevel%\n'
        f'cl /nologo /std:c++20 /EHsc /W4 /WX /I"{ROOT / "src"}" "{cpp}" '
        f'/Fe:"{cpp.with_suffix(".exe")}" /Fo:"{cpp.with_suffix(".obj")}"\n'
        'if errorlevel 1 exit /b %errorlevel%\n'
        f'"{cpp.with_suffix(".exe")}"\n', encoding='utf-8', newline='\r\n')
    subprocess.run(['cmd.exe', '/d', '/c', str(cmd)], check=True, cwd=folder)
