#!/usr/bin/env python3
"""Extract downloaded host Ruby packages locally; never install system packages."""
import argparse
import hashlib
import json
from pathlib import Path
import shlex
import subprocess


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--directory', type=Path, default=Path(__file__).resolve().parents[1] / 'build/host-tools')
    args = parser.parse_args()
    base = args.directory.resolve()
    packages = sorted((base / 'ruby-packages').glob('*.deb'))
    if not packages:
        parser.error('download ruby3.3, libruby3.3 and rubygems-integration with apt-get download into directory/ruby-packages first')
    root = base / 'ruby-root'
    root.mkdir(parents=True, exist_ok=True)
    manifest = {}
    for package in packages:
        metadata = subprocess.check_output(['dpkg-deb', '-f', str(package), 'Package', 'Version', 'Architecture'], text=True)
        manifest[package.name] = {'sha256': hashlib.sha256(package.read_bytes()).hexdigest(), 'metadata': metadata}
        subprocess.run(['dpkg-deb', '-x', str(package), str(root)], check=True)
    binary = root / 'usr/bin/ruby3.3'
    if not binary.exists():
        parser.error('packages did not contain Ruby 3.3')
    launcher = base / 'bin/ruby'
    launcher.parent.mkdir(exist_ok=True)
    library = shlex.quote(str(root / 'usr/lib/x86_64-linux-gnu'))
    rubylib = shlex.quote(':'.join(str(root / path) for path in ('usr/lib/ruby/3.3.0', 'usr/lib/x86_64-linux-gnu/ruby/3.3.0')))
    launcher.write_text('#!/bin/sh\nexport LD_LIBRARY_PATH=' + library + '${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}\n'
                        'export RUBYLIB=' + rubylib + '${RUBYLIB:+:$RUBYLIB}\nexec ' + shlex.quote(str(binary)) + ' "$@"\n')
    launcher.chmod(0o755)
    version = subprocess.check_output([str(launcher), '-rjson', '-e', 'puts RUBY_DESCRIPTION'], text=True).strip()
    (base / 'ruby-packages/manifest.json').write_text(json.dumps({'packages': manifest, 'interpreter': version}, indent=2) + '\n')
    print(version)
    print(launcher)


if __name__ == '__main__':
    main()
