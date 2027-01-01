#!/usr/bin/env python3
"""Package the staged plugin, with the Viewer inside it, for extraction into VPX's plugins folder."""
import argparse
import configparser
import hashlib
from pathlib import Path
import zipfile

ROOT = Path(__file__).resolve().parents[1]

parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument('--platform', required=True, choices=['macos-arm64', 'linux-x64', 'windows-x64'])
parser.add_argument('--build-dir', type=Path, default=ROOT / 'build')
args = parser.parse_args()

plugin = args.build_dir / 'scoretracker'
viewer = args.build_dir / 'scoretracker-viewer'
config = configparser.ConfigParser()
config.read(plugin / 'plugin.cfg', encoding='utf-8')
module = config['libraries'][args.platform.replace('-', '.')].strip('"')
if not (plugin / module).is_file() or not viewer.is_dir():
    raise SystemExit(f'Build the plugin and the Viewer first: {args.build_dir}')

# Of the plugin, only these files go into the ZIP, so a scores.json left in the build folder is never released.
files = {path: path.relative_to(plugin) for path in
         [plugin / 'plugin.cfg', plugin / module, plugin / 'README.txt', *sorted((plugin / 'licenses').glob('*'))]}
files |= {path: Path('viewer') / path.relative_to(viewer) for path in sorted(viewer.rglob('*')) if not path.is_dir()}
revisions = ROOT / 'third-party/include/revisions.txt'
if revisions.exists():
    files[revisions] = Path('sdk-revisions.txt')

version = (ROOT / 'VERSION').read_text(encoding='utf-8').strip()
output = ROOT / 'dist' / f'scoretracker-{version}-{args.platform}.zip'
output.parent.mkdir(exist_ok=True)
with zipfile.ZipFile(output, 'w', zipfile.ZIP_DEFLATED) as archive:
    for path, name in files.items():
        if not path.is_file() or path.is_symlink():
            raise SystemExit(f'Invalid package file: {path}')
        archive.write(path, Path('scoretracker') / name)
checksum = hashlib.sha256(output.read_bytes()).hexdigest()
output.with_suffix('.zip.sha256').write_text(f'{checksum}  {output.name}\n', encoding='utf-8')
print(output)
