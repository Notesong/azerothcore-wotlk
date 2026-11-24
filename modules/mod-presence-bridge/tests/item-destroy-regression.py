"""Compile actual item destruction methods against isolated fake inventory; no game connection."""
from pathlib import Path
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[1]
production = (ROOT / 'src/PresenceBridge.cpp').read_text(encoding='utf-8')
def section(start, end):
    begin = production.index(start)
    return production[begin:production.index(end, begin)]

helpers = section('std::string Text(', 'std::string Timestamp(')
helpers += section('bool CarriedItem(', 'struct CookingRecipe\n')
helpers += section('Json::object ItemDestroyState(', 'Json::object ItemFacts(')
response = section('    Json::object Response(', '    Json::object Request(')
methods = section('    std::optional<Json::object> ItemDestroyReceipt(', '    Json::object LootRollAction(')
template = Path(__file__).with_suffix('.cpp.in').read_text(encoding='utf-8')
for placeholder, code in [('@@PRODUCTION_HELPERS@@', helpers), ('@@PRODUCTION_RESPONSE@@', response),
    ('@@PRODUCTION_METHODS@@', methods)]:
    assert template.count(placeholder) == 1
    template = template.replace(placeholder, code)
with tempfile.TemporaryDirectory(prefix='presence-item-destroy-') as work:
    work = Path(work)
    cpp = work / 'item-destroy-regression.cpp'
    cpp.write_text(template, encoding='utf-8', newline='\n')
    cmd = work / 'run.cmd'
    cmd.write_text('@echo off\ncall C:\\Games\\AzerothCore\\tools\\VSBuildTools\\VC\\Auxiliary\\Build\\vcvars64.bat >nul\n'
        'if errorlevel 1 exit /b %errorlevel%\n'
        'cl /nologo /std:c++20 /EHsc /W4 /WX '
        '/I"C:\\Games\\AzerothCore\\tools\\boost_1_81_0" '
        f'"{cpp}" /Fe:"{cpp.with_suffix(".exe")}" /Fo:"{cpp.with_suffix(".obj")}"\n'
        'if errorlevel 1 exit /b %errorlevel%\n'
        f'"{cpp.with_suffix(".exe")}"\n', encoding='utf-8', newline='\r\n')
    subprocess.run(['cmd.exe', '/d', '/c', str(cmd)], check=True, cwd=work)
