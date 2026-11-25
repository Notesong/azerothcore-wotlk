"""Compile actual read-only object/transport facts against isolated native-shaped state."""
from pathlib import Path
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[1]
production = (ROOT/'src/PresenceBridge.cpp').read_text(encoding='utf-8')
start = production.index('Json::object PositionOf(')
end = production.index('Json::object HomeBindSnapshot(', start)
text = Path(__file__).with_suffix('.cpp.in').read_text(encoding='utf-8')
assert text.count('@@PRODUCTION_FACTS@@') == 1
text = text.replace('@@PRODUCTION_FACTS@@', production[start:end])
with tempfile.TemporaryDirectory(prefix='presence-transport-awareness-') as folder:
    folder = Path(folder)
    cpp = folder/'transport-awareness.cpp'
    cpp.write_text(text, encoding='utf-8', newline='\n')
    cmd = folder/'run.cmd'
    setup = r'C:\Games\AzerothCore\tools\VSBuildTools\VC\Auxiliary\Build\vcvars64.bat'
    cmd.write_text(f'@echo off\ncall "{setup}" >nul\n'
        'if errorlevel 1 exit /b %errorlevel%\n'
        'cl /nologo /std:c++20 /EHsc /W4 /WX /I"C:\\Games\\AzerothCore\\tools\\boost_1_81_0" '
        f'/I"{ROOT/"tests"}" "{cpp}" /Fe:"{cpp.with_suffix(".exe")}" /Fo:"{cpp.with_suffix(".obj")}"\n'
        'if errorlevel 1 exit /b %errorlevel%\n'
        f'"{cpp.with_suffix(".exe")}"\n', encoding='utf-8', newline='\r\n')
    subprocess.run(['cmd.exe', '/d', '/c', str(cmd)], check=True, cwd=folder)
