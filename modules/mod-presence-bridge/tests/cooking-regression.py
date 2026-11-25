"""Compile actual native Cooking policies, dispatch and receipts against isolated fixtures."""
from pathlib import Path
import subprocess
import json
import tempfile

ROOT=Path(__file__).resolve().parents[1]
production=(ROOT/'src/PresenceBridge.cpp').read_text(encoding='utf-8')
def section(start,end):
    begin=production.index(start)
    return production[begin:production.index(end,begin)]
parts={
    '@@PRODUCTION_GLOBALS@@':section('std::string Text(', 'std::string Timestamp(')
        +section('bool CarriedItem(', 'struct ConsumableUse\n')
        +section('struct ConsumableUse\n','void FenceItemUseFacts('),
    '@@PRODUCTION_PENDING@@':section('struct PendingItemUse\n','struct TameAttempt\n'),
    '@@PRODUCTION_RESPONSE@@':section('    Json::object Response(', '    Json::object Request('),
    '@@PRODUCTION_METHODS@@':section('    void ClearCookingMotion(', '    Json::object ItemUseIdentity('),
    '@@PRODUCTION_LOOT@@':section('    Json::object StoreLootWindow(', '    Json::object NamedEmoteAction('),
    '@@PRODUCTION_ITEM_USE@@':section('    Json::object ItemUseIdentity(', '    void CaptureItemUsePacket(')
        +section('    void ProcessItemUse(', '    Json::object UseItemAction('),
}
text=Path(__file__).with_suffix('.cpp.in').read_text(encoding='utf-8')
for key,value in parts.items():
    assert text.count(key)==1
    text=text.replace(key,value)
with tempfile.TemporaryDirectory(prefix='presence-cooking-') as work:
    work=Path(work);cpp=work/'cooking-regression.cpp';cpp.write_text(text,encoding='utf-8',newline='\n')
    cmd=work/'run.cmd'
    cmd.write_text('@echo off\ncall C:\\Games\\AzerothCore\\tools\\VSBuildTools\\VC\\Auxiliary\\Build\\vcvars64.bat >nul\n'
        'if errorlevel 1 exit /b %errorlevel%\n'
        'cl /nologo /std:c++20 /EHsc /W4 /WX /I"C:\\Games\\AzerothCore\\tools\\boost_1_81_0" '
        f'/I"{ROOT/"src"}" /I"{ROOT/"tests"}" "{cpp}" /Fe:"{cpp.with_suffix(".exe")}" /Fo:"{cpp.with_suffix(".obj")}"\n'
        'if errorlevel 1 exit /b %errorlevel%\n'
        f'"{cpp.with_suffix(".exe")}"\n',encoding='utf-8',newline='\r\n')
    result = subprocess.run(['cmd.exe', '/d', '/c', str(cmd)], cwd=work, capture_output=True, text=True)
    for line in result.stdout.splitlines():
        if line.startswith('COOKING_BATCH_FIXTURES='):
            fixtures = json.loads(line.split('=', 1)[1])
            (ROOT / 'cooking-batch-native-fixtures.json').write_text(
                json.dumps(fixtures, indent=2) + '\n', encoding='utf-8')
        else:
            print(line)
    if result.stderr:
        print(result.stderr)
    result.check_returncode()
