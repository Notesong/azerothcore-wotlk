"""Compile actual native approach facts, path selection and arrival handling against isolated state."""
from pathlib import Path
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[1]
production = (ROOT / 'src/PresenceBridge.cpp').read_text(encoding='utf-8')


def section(start, end):
    begin = production.index(start)
    return production[begin:production.index(end, begin)]


parts = {
    '@@PRODUCTION_HELPERS@@': section('std::string Text(', 'std::string Timestamp('),
    '@@PRODUCTION_GLOBALS@@': section('ApproachPoint ApproachPosition(', 'bool CarriedItem('),
    '@@PRODUCTION_RESPONSE@@': section('    Json::object Response(', '    Json::object Request('),
    '@@PRODUCTION_METHODS@@': section('    WorldObject* MatchApproachCenter(', '    Json::object ActionImpl('),
}
text = Path(__file__).with_suffix('.cpp.in').read_text(encoding='utf-8')
for key, value in parts.items():
    assert text.count(key) == 1
    text = text.replace(key, value)
with tempfile.TemporaryDirectory(prefix='presence-approach-bridge-') as folder:
    folder = Path(folder)
    cpp = folder / 'approach-bridge.cpp'
    cpp.write_text(text, encoding='utf-8', newline='\n')
    cmd = folder / 'run.cmd'
    setup = r'C:\Games\AzerothCore\tools\VSBuildTools\VC\Auxiliary\Build\vcvars64.bat'
    cmd.write_text(f'@echo off\ncall "{setup}" >nul\n'
        'if errorlevel 1 exit /b %errorlevel%\n'
        'cl /nologo /std:c++20 /EHsc /W4 /WX /I"C:\\Games\\AzerothCore\\tools\\boost_1_81_0" '
        f'/I"{ROOT / "src"}" /I"{ROOT / "tests"}" "{cpp}" '
        f'/Fe:"{cpp.with_suffix(".exe")}" /Fo:"{cpp.with_suffix(".obj")}"\n'
        'if errorlevel 1 exit /b %errorlevel%\n'
        f'"{cpp.with_suffix(".exe")}"\n', encoding='utf-8', newline='\r\n')
    subprocess.run(['cmd.exe', '/d', '/c', str(cmd)], check=True, cwd=folder)
