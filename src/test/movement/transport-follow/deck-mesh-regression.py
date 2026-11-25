"""Extract current Follow code and query a TEMP mesh cache generated from the local installed VMAP."""
from pathlib import Path
import argparse
import hashlib
import json
import struct
import subprocess
import tempfile

def export_mesh(source, destination):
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
    assert len(triangles) == 2931
    with destination.open('wb') as stream:
        stream.write(b'PFMESH01')
        stream.write(struct.pack('<I', len(triangles)))
        for triangle in triangles:
            stream.write(struct.pack('<9f', *triangle))

def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--receipt', type=Path, help='Optional sanitized native route receipt path')
    arguments = parser.parse_args()
    here = Path(__file__).resolve().parent
    candidates = [p for p in here.parents
        if (p / 'src/server/game/Movement/MovementGenerators/TargetedMovementGenerator.cpp').is_file()]
    root = next((p for p in candidates if (p / 'CMakeLists.txt').is_file()), candidates[0])
    source = root / 'src/server/game/Movement/MovementGenerators/TargetedMovementGenerator.cpp'
    production = source.read_text('utf-8')
    begin = production.index('// Transport paths are local to the carrier.')
    end = production.index('template<class T>\nbool FollowMovementGenerator<T>::DoUpdate', begin)
    text = Path(__file__).with_suffix('.cpp.in').read_text('utf-8').replace('@@PRODUCTION@@', production[begin:end])
    with tempfile.TemporaryDirectory(prefix='local-deck-mesh-') as temporary:
        directory = Path(temporary)
        binary = directory / 'local-carrier-mesh.bin'
        route_receipt = directory / 'native-route.json'
        export_mesh(Path('C:/Games/AzerothCore/server/data/vmaps/Transport_Zeppelin.wmo.vmo'), binary)
        cpp = directory / 'deck-mesh.cpp'
        cpp.write_text(text, encoding='utf-8', newline='\n')
        executable = cpp.with_suffix('.exe')
        setup = Path('C:/Games/AzerothCore/tools/VSBuildTools/VC/Auxiliary/Build/vcvars64.bat')
        command = directory / 'run.cmd'
        command.write_text('@echo off\n' + f'call "{setup}" >nul\n'
            + 'if errorlevel 1 exit /b %errorlevel%\n'
            + f'cl /nologo /std:c++20 /EHsc /W4 /WX /I"{here}" "{cpp}" '
            + f'/Fe:"{executable}" /Fo:"{cpp.with_suffix(".obj")}"\n'
            + 'if errorlevel 1 exit /b %errorlevel%\n'
            + f'"{executable}" "{binary}" "{route_receipt}"\n', encoding='utf-8', newline='\r\n')
        result = subprocess.run(['cmd.exe', '/d', '/c', str(command)], cwd=directory, check=True,
            capture_output=True, text=True, encoding='utf-8', errors='replace')
        print(result.stdout.strip())
        if arguments.receipt:
            receipt = {'schema': 'vesper-native-local-mesh-route/v1',
                'native_source_sha256': hashlib.sha256(production.encode('utf-8')).hexdigest(),
                'mesh_reader_sha256': hashlib.sha256((here / 'transport-follow-mesh.h').read_bytes()).hexdigest(),
                'fixture_sha256': hashlib.sha256(Path(__file__).with_suffix('.cpp.in').read_bytes()).hexdigest(),
                'result': json.loads(route_receipt.read_text('utf-8')), 'compiler_output': result.stdout.strip(),
                'asset_data_embedded': False, 'temporary_mesh_export_removed_after_run': True,
                'live_calls': False,
                'world_collision_limit': 'Static and dynamic world maps are isolated test fixtures'}
            arguments.receipt.parent.mkdir(parents=True, exist_ok=True)
            arguments.receipt.write_text(json.dumps(receipt, indent=2) + '\n', encoding='utf-8', newline='\n')
            print(json.dumps({'receipt': str(arguments.receipt),
                'sha256': hashlib.sha256(arguments.receipt.read_bytes()).hexdigest()}))

if __name__ == '__main__':
    main()
