"""Extract actual new-passenger contact and query a TEMP export of installed collision data."""
from pathlib import Path
import argparse
import hashlib
import json
import struct
import subprocess
import tempfile

def export_mesh(source, destination, expected_count):
    raw = source.read_bytes()
    cursor = 0
    triangles = []
    while True:
        begin = raw.find(b'VERT', cursor)
        if begin < 0:
            break
        _, count = struct.unpack_from('<II', raw, begin + 4)
        end = begin + 12 + count * 12
        if not 0 < count < 100000 or end + 12 > len(raw) or raw[end:end + 4] != b'TRIM':
            cursor = begin + 4
            continue
        vertices = [struct.unpack_from('<3f', raw, begin + 12 + i * 12) for i in range(count)]
        _, triangle_count = struct.unpack_from('<II', raw, end + 4)
        finish = end + 12 + triangle_count * 12
        assert finish <= len(raw) and raw[finish:finish + 4] == b'MBIH'
        for i in range(triangle_count):
            indices = struct.unpack_from('<3I', raw, end + 12 + i * 12)
            assert max(indices) < count
            triangles.append(tuple(value for index in indices for value in vertices[index]))
        cursor = finish
    assert len(triangles) == expected_count
    with destination.open('wb') as stream:
        stream.write(b'PFMESH01')
        stream.write(struct.pack('<I', len(triangles)))
        for triangle in triangles:
            stream.write(struct.pack('<9f', *triangle))

def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--production', type=Path)
    parser.add_argument('--legacy', action='store_true')
    parser.add_argument('--receipt', type=Path)
    arguments = parser.parse_args()
    here = Path(__file__).resolve().parent
    source = arguments.production or here.parent / 'src/PresenceBridge.cpp'
    production = source.read_text('utf-8')
    begin = production.index('bool OwnedTransportContact(')
    end = production.index('Transport* OwnedTransportSupport(', begin)
    text = Path(__file__).with_suffix('.cpp.in').read_text('utf-8')
    text = text.replace('@@CONTACT@@', production[begin:end])
    with tempfile.TemporaryDirectory(prefix='owned-footprint-mesh-') as temporary:
        folder = Path(temporary)
        binary = folder / 'local-carrier.bin'
        model = Path('C:/Games/AzerothCore/server/data/vmaps/Transport_Zeppelin.wmo.vmo')
        export_mesh(model, binary, 2931)
        door_model = model.parent / 'Undeadelevatordoor.m2.vmo'
        lift_model = model.parent / 'Undeadelevator.m2.vmo'
        door_binary = folder / 'local-door.bin'
        lift_binary = folder / 'local-lift.bin'
        export_mesh(door_model, door_binary, 12)
        export_mesh(lift_model, lift_binary, 68)
        cpp = folder / 'contact.cpp'
        cpp.write_text(text, encoding='utf-8', newline='\n')
        setup = Path('C:/Games/AzerothCore/tools/VSBuildTools/VC/Auxiliary/Build/vcvars64.bat')
        command = folder / 'run.cmd'
        executable = cpp.with_suffix('.exe')
        expectation = 'legacy' if arguments.legacy else 'new'
        command.write_text('@echo off\n' + f'call "{setup}" >nul\n'
            + 'if errorlevel 1 exit /b %errorlevel%\n'
            + f'cl /nologo /std:c++20 /EHsc /W4 /WX /I"{here}" "{cpp}" '
            + f'/Fe:"{executable}" /Fo:"{cpp.with_suffix(".obj")}"\n'
            + 'if errorlevel 1 exit /b %errorlevel%\n'
            + f'"{executable}" "{binary}" "{expectation}" '
            + f'"{door_binary}" "{lift_binary}"\n', encoding='utf-8', newline='\r\n')
        result = subprocess.run(['cmd.exe', '/d', '/c', str(command)], cwd=folder,
            capture_output=True, text=True, encoding='utf-8', errors='replace')
        print(result.stdout.strip())
        if result.stderr:
            print(result.stderr.strip())
        if result.returncode:
            raise SystemExit(result.returncode)
        if arguments.receipt:
            receipt = {'schema': 'vesper-owned-contact-local-mesh/v2',
                'production_sha256': hashlib.sha256(source.read_bytes()).hexdigest(),
                'model_sha256': hashlib.sha256(model.read_bytes()).hexdigest(),
                'door_model_sha256': hashlib.sha256(door_model.read_bytes()).hexdigest(),
                'lift_model_sha256': hashlib.sha256(lift_model.read_bytes()).hexdigest(),
                'test_sha256': hashlib.sha256(Path(__file__).with_suffix('.cpp.in').read_bytes()).hexdigest(),
                'expected': expectation, 'output': result.stdout.strip(),
                'temporary_mesh_export_removed': True, 'asset_embedded': False,
                'live_calls': False,
                'limitations': 'Actual carrier triangles; minimal player/model adapter, no native Map'}
            arguments.receipt.write_text(json.dumps(receipt, indent=2) + '\n', encoding='utf-8')

if __name__ == '__main__':
    main()
