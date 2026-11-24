"""Compile the actual classifier with isolated spell/item stores; never contact WoW."""
from pathlib import Path
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[1]
production = (ROOT / 'src/PresenceBridge.cpp').read_text(encoding='utf-8')
start = production.index('struct ConsumableUse\n')
end = production.index('Json::object ItemUseState(', start)
code = production[start:end]
template = Path(__file__).with_suffix('.cpp.in').read_text(encoding='utf-8')
assert template.count('@@PRODUCTION_CLASSIFIER@@') == 1
with tempfile.TemporaryDirectory(prefix='presence-utility-consumables-') as work:
    work = Path(work)
    cpp = work / 'utility-consumable-regression.cpp'
    cpp.write_text(template.replace('@@PRODUCTION_CLASSIFIER@@', code), encoding='utf-8', newline='\n')
    cmd = work / 'run.cmd'
    cmd.write_text('@echo off\ncall C:\\Games\\AzerothCore\\tools\\VSBuildTools\\VC\\Auxiliary\\Build\\vcvars64.bat >nul\n'
        'if errorlevel 1 exit /b %errorlevel%\n'
        f'cl /nologo /std:c++20 /EHsc /W4 /WX /I"{ROOT / "src"}" "{cpp}" '
        f'/Fe:"{cpp.with_suffix(".exe")}" /Fo:"{cpp.with_suffix(".obj")}"\n'
        'if errorlevel 1 exit /b %errorlevel%\n'
        f'"{cpp.with_suffix(".exe")}"\n', encoding='utf-8', newline='\r\n')
    subprocess.run(['cmd.exe', '/d', '/c', str(cmd)], check=True, cwd=work)
