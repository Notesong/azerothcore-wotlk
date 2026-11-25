"""Compile the actual staged contact/reconciliation methods, never a live server."""
from pathlib import Path
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[1]
production = (ROOT/'src/PresenceBridge.cpp').read_text(encoding='utf-8')
contact = production[production.index('bool OwnedTransportContact('):production.index('struct Actor\n')]
reconcile = production[production.index('    bool ReconcileOwnedTransport('):production.index('    void Update()',
    production.index('    bool ReconcileOwnedTransport('))]
text = Path(__file__).with_suffix('.cpp.in').read_text(encoding='utf-8')
text = text.replace('@@CONTACT@@', contact).replace('@@RECONCILE@@', reconcile)
assert '@@CONTACT@@' not in text and '@@RECONCILE@@' not in text
assert 'if (!ReconcileOwnedTransport(name, *actor, player) || !registered())' in production
assert production.index('if (player->IsBeingTeleportedFar())') < production.index('if (!ReconcileOwnedTransport(name, *actor, player)')
assert production.index('if (player->IsBeingTeleportedNear())') < production.index('if (!ReconcileOwnedTransport(name, *actor, player)')
with tempfile.TemporaryDirectory(prefix='presence-transport-motion-') as folder:
    folder = Path(folder); cpp = folder/'transport-motion.cpp'
    cpp.write_text(text, encoding='utf-8', newline='\n')
    cmd = folder/'run.cmd'
    setup = r'C:\Games\AzerothCore\tools\VSBuildTools\VC\Auxiliary\Build\vcvars64.bat'
    cmd.write_text(f'@echo off\ncall "{setup}" >nul\n'
        'if errorlevel 1 exit /b %errorlevel%\n'
        'cl /nologo /std:c++20 /EHsc /W4 /WX /I"C:\\Games\\AzerothCore\\tools\\boost_1_81_0" '
        f'"{cpp}" /Fe:"{cpp.with_suffix(".exe")}" /Fo:"{cpp.with_suffix(".obj")}"\n'
        'if errorlevel 1 exit /b %errorlevel%\n'
        f'"{cpp.with_suffix(".exe")}"\n', encoding='utf-8', newline='\r\n')
    subprocess.run(['cmd.exe', '/d', '/c', str(cmd)], check=True, cwd=folder)
