"""Compile the pure observed food/drink visual policy against isolated fixtures; never contact a realm."""
from pathlib import Path
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[1]
with tempfile.TemporaryDirectory(prefix='presence-observed-visuals-') as work:
    work = Path(work)
    source = ROOT / 'tests/observed-visuals-regression.cpp'
    executable = work / 'observed-visuals-regression.exe'
    command = work / 'run.cmd'
    command.write_text('@echo off\n'
        'call C:\\Games\\AzerothCore\\tools\\VSBuildTools\\VC\\Auxiliary\\Build\\vcvars64.bat >nul\n'
        'if errorlevel 1 exit /b %errorlevel%\n'
        f'cl /nologo /std:c++20 /EHsc /W4 /WX /I"{ROOT / "src"}" "{source}" '
        f'/Fe:"{executable}" /Fo:"{work / "visuals.obj"}"\n'
        'if errorlevel 1 exit /b %errorlevel%\n'
        f'"{executable}"\n', encoding='utf-8', newline='\r\n')
    subprocess.run(['cmd.exe', '/d', '/c', str(command)], cwd=work, check=True)
