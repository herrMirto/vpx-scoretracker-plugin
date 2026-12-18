#!/usr/bin/env python3
"""Archive the native Viewer staged by CMake in build/scoretracker-viewer/."""
import argparse
import hashlib
from pathlib import Path
import subprocess
import zipfile
ROOT = Path(__file__).resolve().parents[1]
PLATFORMS = ('macos-arm64', 'macos-x64', 'linux-x64', 'linux-aarch64', 'windows-x64')
README = '''ScoreTracker Viewer

Extract the entire archive before opening ScoreTracker.
On Linux, preserve executable permissions; WebKitGTK 4.1 (libwebkit2gtk-4.1) must be installed.
On Windows, the Microsoft Edge WebView2 Runtime (included in Windows 10 and 11) is used.
Install the separate plugin ZIP in the VPX plugins directory.
'''


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--platform', required=True, choices=PLATFORMS)
    parser.add_argument('--build-dir', default='build', help='CMake build directory (default: build)')
    args = parser.parse_args()
    version = (ROOT / 'VERSION').read_text(encoding='utf-8').strip()
    stage = ROOT / args.build_dir / 'scoretracker-viewer'
    source = stage / ('ScoreTracker.app' if args.platform.startswith('macos-') else 'ScoreTracker')
    if not source.is_dir():
        raise SystemExit('Build the Viewer first: bash viewer/build.sh')
    output = ROOT / 'dist' / f'scoretracker-viewer-{version}-{args.platform}.zip'
    output.parent.mkdir(exist_ok=True)
    output.unlink(missing_ok=True)
    if args.platform.startswith('macos-'):
        subprocess.run(['ditto', '-c', '-k', '--keepParent', str(source), str(output)], check=True)
    else:
        with zipfile.ZipFile(output, 'w', zipfile.ZIP_DEFLATED) as archive:
            for path in sorted(source.rglob('*')):
                archive.write(path, (Path('ScoreTracker') / path.relative_to(source)).as_posix())
    with zipfile.ZipFile(output, 'a', zipfile.ZIP_DEFLATED) as archive:
        archive.writestr('README.txt', README)
        archive.write(ROOT / 'LICENSE', 'LICENSE.txt')
    output.with_suffix('.zip.sha256').write_text(f'{hashlib.sha256(output.read_bytes()).hexdigest()}  {output.name}\n', encoding='utf-8')
    print(output)


if __name__ == '__main__':
    main()
