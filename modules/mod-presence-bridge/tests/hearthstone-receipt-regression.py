"""Test actual native readiness and receipt code with fake inventory/player state only."""
from pathlib import Path
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[1]
production = (ROOT / 'src/PresenceBridge.cpp').read_text(encoding='utf-8')
def section(start, end):
    begin = production.index(start)
    return production[begin:production.index(end, begin)]

classifier_fixture = Path(__file__).with_name('utility-consumable-regression.cpp.in').read_text(encoding='utf-8')
classifier_fixture = classifier_fixture.split('// Extracted verbatim from the staged production source')[0]
template = Path(__file__).with_suffix('.cpp.in').read_text(encoding='utf-8')
sections = {
    '@@CLASSIFIER_FIXTURE@@': classifier_fixture,
    '@@PRODUCTION_HELPERS@@': section('std::string Text(', 'std::string Timestamp(')
        + section('bool CarriedItem(', 'struct CookingRecipe\n'),
    '@@PRODUCTION_CLASSIFIER@@': section('struct ConsumableUse\n', 'Json::object ItemUseState('),
    '@@PRODUCTION_USE_STATE@@': section('Json::object ItemUseState(', 'void FenceItemUseFacts('),
    '@@PRODUCTION_PENDING@@': section('struct PendingItemUse\n', 'struct TameAttempt\n'),
    '@@PRODUCTION_IDENTITY_AND_SAMPLE@@': section('    Json::object ItemUseIdentity(', '    void CaptureItemUsePacket('),
    '@@PRODUCTION_RECEIPT@@': section('    void ProcessItemUse(', '    Json::object UseItemAction('),
    '@@PRODUCTION_RESPONSE@@': section('    Json::object Response(', '    Json::object Request('),
    '@@PRODUCTION_USE_ACTION@@': section('    Json::object UseItemAction(', '    std::optional<Json::object> ItemDestroyReceipt('),
}
for placeholder, code in sections.items():
    assert template.count(placeholder) == 1
    template = template.replace(placeholder, code)
with tempfile.TemporaryDirectory(prefix='presence-hearthstone-receipt-') as work:
    work = Path(work)
    cpp = work / 'hearthstone-receipt-regression.cpp'
    cpp.write_text(template, encoding='utf-8', newline='\n')
    cmd = work / 'run.cmd'
    cmd.write_text('@echo off\ncall C:\\Games\\AzerothCore\\tools\\VSBuildTools\\VC\\Auxiliary\\Build\\vcvars64.bat >nul\n'
        'if errorlevel 1 exit /b %errorlevel%\n'
        'cl /nologo /std:c++20 /EHsc /W4 /WX '
        '/I"C:\\Games\\AzerothCore\\tools\\boost_1_81_0" '
        f'/I"{ROOT / "src"}" "{cpp}" /Fe:"{cpp.with_suffix(".exe")}" /Fo:"{cpp.with_suffix(".obj")}"\n'
        'if errorlevel 1 exit /b %errorlevel%\n'
        f'"{cpp.with_suffix(".exe")}"\n', encoding='utf-8', newline='\r\n')
    subprocess.run(['cmd.exe', '/d', '/c', str(cmd)], check=True, cwd=work)
